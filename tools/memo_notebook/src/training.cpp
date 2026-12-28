#include "kadoka/memo/training.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/training/checkpoint_store.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>

namespace kadoka::memo {
namespace {

/* {"責務": "駒の価値の合計差を手番color側から数える（価値は仮の値 #441）", "引数": {"position": "局面", "color": "視点"}, "戻り値": "駒得"} */
int material(const shogi::Position& position, shogi::Color color) {
    static constexpr int kValue[15] = {0, 1, 3, 4, 5, 6, 8, 10, 0, 7, 6, 6, 6, 12, 14}; // 仮の値 (#441)
    int total = 0;
    for (const auto& piece : position.board()) {
        if (!piece.empty())
            total += (piece.color == color ? 1 : -1) * kValue[static_cast<int>(piece.type)];
    }
    for (std::size_t index = 0; index < 7; ++index) {
        const int difference = static_cast<int>(position.hands().black[index]) - position.hands().white[index];
        total += (color == shogi::Color::Black ? 1 : -1) * difference * kValue[index + 1];
    }
    return total;
}

/* {"責務": "終局していればlearnerから見た結果を返す", "引数": {"history": "開始からの全局面", "learner": "視点"}, "戻り値": "継続中はnullopt、それ以外は1・0・-1"} */
std::optional<int> result_of(const std::vector<shogi::Position>& history, shogi::Color learner) {
    const auto repetition = shogi::adjudicate_repetition(history);
    if (repetition.status != shogi::RepetitionStatus::None) {
        if (repetition.status == shogi::RepetitionStatus::Draw)
            return 0;
        const auto loser = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck ? shogi::Color::Black
                                                                                                  : shogi::Color::White;
        return loser == learner ? -1 : 1;
    }
    const auto terminal = shogi::adjudicate_terminal_position(history.back());
    if (terminal.status == shogi::TerminalPositionStatus::Ongoing)
        return std::nullopt;
    if (!terminal.winner)
        return 0;
    return *terminal.winner == learner ? 1 : -1;
}

/* {"責務": "設定の要約を作る（checkpointの互換判定）", "引数": {"config": "設定"}, "戻り値": "要約文字列"} */
std::string config_hash(const ExploreConfig& config) {
    std::ostringstream text;
    text << config.initial_sfen << '|' << static_cast<int>(config.learner) << '|' << config.step_budget << '|'
         << config.explore_length << '|' << config.seed << config.keep_archive << config.use_return
         << config.novelty_only << config.joint;
    return std::to_string(fingerprint(text.str()));
}

} // namespace

Opponent random_opponent() {
    return {"random.v1", [](const shogi::Position&, const std::vector<shogi::Move>& legal, std::mt19937_64& random) {
                return static_cast<std::size_t>(random() % legal.size());
            }};
}

Opponent material_opponent() {
    return {"material.v1",
            [](const shogi::Position& position, const std::vector<shogi::Move>& legal, std::mt19937_64& random) {
                std::vector<std::size_t> best;
                int score = INT32_MIN;
                for (std::size_t index = 0; index < legal.size(); ++index) {
                    const int value = material(position.after_move(legal[index]), position.side_to_move());
                    if (value > score) {
                        score = value;
                        best.clear();
                    }
                    if (value == score)
                        best.push_back(index);
                }
                return best[random() % best.size()];
            }};
}

Opponent engine_opponent(shogi::Engine& engine, shogi::SearchLimits limits) {
    return {engine.name(), [&engine, limits](const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                             std::mt19937_64&) {
                const auto wanted = shogi::move_to_usi(engine.search(position, limits).best_move);
                for (std::size_t index = 0; index < legal.size(); ++index) {
                    if (shogi::move_to_usi(legal[index]) == wanted)
                        return index;
                }
                throw std::runtime_error("opponent engine returned an illegal move");
            }};
}

ExplorerState make_explorer_state(const ExploreConfig& config, ArchiveLimits limits) {
    return {MemoArchive(limits), {}, std::mt19937_64(config.seed)};
}

void explore(ExplorerState& state, const ExploreConfig& config, const Opponent& opponent,
             std::uint64_t max_iterations) {
    for (std::uint64_t round = 0; round < max_iterations && state.stats.steps < config.step_budget; ++round) {
        std::vector<std::string> moves;
        std::uint64_t parent = 0;
        ReplayResult current = replay(config.initial_sfen, {});
        if (config.use_return) {
            if (CellRecord* chosen = state.archive.select(state.random, config.novelty_only)) {
                ++chosen->return_attempts;
                ++state.stats.return_attempts;
                auto restored = replay(chosen->initial_sfen, chosen->trajectory);
                if (restored.exact_history_key == chosen->exact_history_key &&
                    verify_snapshot(chosen->snapshot_sfen, restored)) {
                    ++chosen->return_successes;
                    ++state.stats.return_successes;
                    parent = fingerprint(chosen->exact_history_key);
                    moves = chosen->trajectory;
                    current = std::move(restored);
                    if (chosen->frontier_count > 0)
                        --chosen->frontier_count;
                }
            }
        }
        ++state.stats.iterations;
        if (!config.keep_archive)
            state.archive = MemoArchive(state.archive.limits());
        const std::uint64_t before = state.stats.steps;
        for (std::uint64_t step = 0; step < config.explore_length && state.stats.steps < config.step_budget; ++step) {
            if (result_of(current.positions, config.learner))
                break;
            const auto& position = current.positions.back();
            const auto legal = shogi::generate_legal_moves(position);
            const bool learner_turn = position.side_to_move() == config.learner;
            const std::size_t index = config.joint || learner_turn
                                          ? static_cast<std::size_t>(state.random() % legal.size())
                                          : opponent.choose(position, legal, state.random);
            moves.push_back(shogi::move_to_usi(legal.at(index)));
            current = replay(config.initial_sfen, moves);
            ++state.stats.steps;
            const auto& reached = current.positions.back();
            CellRecord record;
            record.coarse_key = make_cell_key(reached);
            record.initial_sfen = config.initial_sfen;
            record.exact_history_key = current.exact_history_key;
            record.snapshot_sfen = reached.to_sfen();
            record.trajectory = moves;
            record.parent = parent;
            record.novelty = state.archive.cells().contains({Source::self_generated, record.coarse_key}) ? 0.0 : 1.0;
            record.outcome = result_of(current.positions, config.learner).value_or(0);
            record.frontier_count = shogi::generate_legal_moves(reached).size();
            record.cost = moves.size();
            record.path_kind = config.joint ? PathKind::joint : PathKind::against_opponent;
            record.opponent_policy_version = config.joint ? "none" : opponent.name;
            record.provenance = "explore.v1 seed=" + std::to_string(config.seed);
            if (state.archive.insert(std::move(record)))
                ++state.stats.discovered;
            else
                ++state.stats.duplicates;
        }
        // 開始局面が終局で1手も進めない場合は打ち切る。
        if (state.stats.steps == before && moves.empty())
            break;
    }
}

void save_explorer(const std::filesystem::path& path, const ExplorerState& state, const ExploreConfig& config) {
    training::CheckpointState checkpoint;
    checkpoint.step = state.stats.steps;
    const std::string archive = state.archive.serialize();
    checkpoint.weights.assign(archive.begin(), archive.end());
    std::ostringstream random;
    random << state.random;
    const std::string rng = random.str();
    checkpoint.rng_state.assign(rng.begin(), rng.end());
    checkpoint.metrics = {{"iterations", static_cast<double>(state.stats.iterations)},
                          {"discovered", static_cast<double>(state.stats.discovered)},
                          {"duplicates", static_cast<double>(state.stats.duplicates)},
                          {"return_attempts", static_cast<double>(state.stats.return_attempts)},
                          {"return_successes", static_cast<double>(state.stats.return_successes)}};
    checkpoint.training_config_hash = config_hash(config);
    checkpoint.dataset_version = "memo_archive.v1";
    training::save_checkpoint(path, checkpoint);
}

ExplorerState load_explorer(const std::filesystem::path& path, const ExploreConfig& config) {
    const auto checkpoint = training::load_checkpoint(path, {config_hash(config), "memo_archive.v1"});
    ExplorerState state{
        MemoArchive::deserialize(std::string(checkpoint.weights.begin(), checkpoint.weights.end())), {}, {}};
    std::istringstream random(std::string(checkpoint.rng_state.begin(), checkpoint.rng_state.end()));
    random >> state.random;
    if (!random)
        throw std::runtime_error("broken rng state");
    const auto metric = [&](const char* name) { return static_cast<std::uint64_t>(checkpoint.metrics.at(name)); };
    state.stats = {checkpoint.step,      metric("iterations"),      metric("discovered"),
                   metric("duplicates"), metric("return_attempts"), metric("return_successes")};
    return state;
}

Split split_of(const std::vector<std::string>& trajectory) {
    std::string prefix;
    for (std::size_t index = 0; index < std::min<std::size_t>(4, trajectory.size()); ++index)
        prefix += trajectory[index] + ' ';
    const auto bucket = fingerprint(prefix) % 10;
    return bucket < 8 ? Split::train : bucket == 8 ? Split::selection : Split::holdout;
}

std::vector<ReachRate> measure_reach(const CellRecord& record, shogi::Color learner,
                                     const std::vector<Opponent>& opponents, std::uint64_t trials,
                                     std::mt19937_64& random) {
    std::vector<ReachRate> rates;
    for (const auto& opponent : opponents) {
        ReachRate rate;
        rate.opponent = opponent.name;
        for (std::uint64_t trial = 0; trial < trials; ++trial) {
            std::vector<shogi::Position> history{shogi::Position::from_sfen(record.initial_sfen)};
            std::size_t next_recorded = 0;
            bool deviated = false;
            bool reached = false;
            while (!reached && history.size() <= record.trajectory.size() + 4 && !result_of(history, learner)) {
                const auto position = history.back();
                const auto legal = shogi::generate_legal_moves(position);
                std::size_t index = legal.size();
                if (position.side_to_move() == learner) {
                    // 逸脱後は、記録経路の残りで今も合法な最初の自分の手へ戻る。
                    for (std::size_t step = next_recorded; step < record.trajectory.size() && index == legal.size();
                         step += 2) {
                        for (std::size_t candidate = 0; candidate < legal.size(); ++candidate) {
                            if (shogi::move_to_usi(legal[candidate]) == record.trajectory[step])
                                index = candidate;
                        }
                    }
                    if (index == legal.size())
                        index = material_opponent().choose(position, legal, random);
                } else {
                    index = opponent.choose(position, legal, random);
                    if (next_recorded < record.trajectory.size() &&
                        shogi::move_to_usi(legal.at(index)) != record.trajectory[next_recorded])
                        deviated = true;
                }
                ++next_recorded;
                history.push_back(position.after_move(legal.at(index)));
                reached = make_cell_key(history.back()) == record.coarse_key;
            }
            ++rate.attempts;
            rate.successes += reached ? 1 : 0;
            rate.deviations += deviated ? 1 : 0;
            rate.recoveries += deviated && reached ? 1 : 0;
        }
        if (rate.attempts > 0) {
            const double n = static_cast<double>(rate.attempts);
            const double p = static_cast<double>(rate.successes) / n;
            const double z2 = 1.96 * 1.96;
            const double center = (p + z2 / (2 * n)) / (1 + z2 / n);
            const double half = 1.96 * std::sqrt(p * (1 - p) / n + z2 / (4 * n * n)) / (1 + z2 / n);
            rate.lower = std::max(0.0, center - half);
            rate.upper = std::min(1.0, center + half);
        }
        rates.push_back(rate);
    }
    return rates;
}

MemoPolicy robustify(const MemoArchive& archive, shogi::Color learner, const std::vector<Opponent>& opponents,
                     const RobustifyConfig& config, std::mt19937_64& random) {
    std::vector<const CellRecord*> records;
    for (const auto& [key, representatives] : archive.cells()) {
        for (const auto& record : representatives) {
            if (record.outcome >= 0 && split_of(record.trajectory) == Split::train)
                records.push_back(&record);
        }
    }
    // 勝ち経路を先に、次に経路の要約順（偏りを避ける）で上限まで使う。
    std::stable_sort(records.begin(), records.end(), [](const CellRecord* a, const CellRecord* b) {
        if (a->outcome != b->outcome)
            return a->outcome > b->outcome;
        return fingerprint(a->exact_history_key) < fingerprint(b->exact_history_key);
    });
    records.resize(std::min(records.size(), config.max_records));
    MemoPolicy policy;
    for (const CellRecord* record : records) {
        double weight = 1.0;
        for (const auto& rate : measure_reach(*record, learner, opponents, config.trials, random))
            weight = std::min(weight, static_cast<double>(rate.successes) / std::max<std::uint64_t>(rate.attempts, 1));
        if (weight <= 0.0)
            continue;
        const auto replayed = replay(record->initial_sfen, record->trajectory);
        for (std::size_t index = 0; index < replayed.moves.size(); ++index) {
            const auto& position = replayed.positions[index];
            if (position.side_to_move() == learner)
                policy.weights[position_key(position)][replayed.moves[index]] += weight * (1 + record->outcome);
        }
    }
    for (std::uint64_t game = 0; game < config.fine_tune_games && !opponents.empty(); ++game) {
        const auto& opponent = opponents[game % opponents.size()];
        std::vector<shogi::Position> history{shogi::Position::startpos()};
        if (!records.empty())
            history = {shogi::Position::from_sfen(records.front()->initial_sfen)};
        std::vector<std::pair<std::string, std::string>> played;
        std::optional<int> result;
        for (int ply = 0; ply < 128 && !(result = result_of(history, learner)); ++ply) { // 手数上限は仮の値 (#441)
            const auto position = history.back();
            const auto legal = shogi::generate_legal_moves(position);
            shogi::Move move;
            if (position.side_to_move() == learner) {
                // 1割は探索のためランダムに指す。割合は仮の値 (#441)
                MemoEngine engine(policy);
                move = random() % 10 == 0 ? legal[random() % legal.size()] : engine.search(position, {}).best_move;
                played.emplace_back(position_key(position), shogi::move_to_usi(move));
            } else {
                move = legal.at(opponent.choose(position, legal, random));
            }
            history.push_back(position.after_move(move));
        }
        if (result && *result != 0) {
            for (const auto& [position, move] : played)
                policy.weights[position][move] += 0.1 * *result; // 学習率は仮の値 (#441)
        }
    }
    return policy;
}

MatchTally play_matches(const MemoPolicy& policy, shogi::Color learner, const Opponent& opponent, std::uint64_t games,
                        std::uint64_t max_plies, std::mt19937_64& random) {
    MemoEngine engine(policy);
    MatchTally tally;
    for (std::uint64_t game = 0; game < games; ++game) {
        std::vector<shogi::Position> history{shogi::Position::startpos()};
        std::optional<int> result;
        for (std::uint64_t ply = 0; ply < max_plies && !(result = result_of(history, learner)); ++ply) {
            const auto position = history.back();
            const auto legal = shogi::generate_legal_moves(position);
            const auto move = position.side_to_move() == learner ? engine.search(position, {}).best_move
                                                                 : legal.at(opponent.choose(position, legal, random));
            history.push_back(position.after_move(move));
        }
        const int value = result.value_or(0);
        ++(value > 0 ? tally.wins : value < 0 ? tally.losses : tally.draws);
    }
    return tally;
}

std::vector<AblationResult> run_ablation(const ExploreConfig& base, const RobustifyConfig& robust,
                                         const Opponent& opponent, std::uint64_t games, std::uint64_t max_plies) {
    std::vector<std::pair<std::string, ExploreConfig>> variants;
    for (const char* name :
         {"full", "self_play", "random_search", "novelty_only", "no_archive", "no_return", "no_robustification"})
        variants.emplace_back(name, base);
    variants[1].second.joint = true;
    variants[2].second.joint = true;
    variants[2].second.use_return = false;
    variants[3].second.novelty_only = true;
    variants[4].second.keep_archive = false;
    variants[4].second.use_return = false;
    variants[5].second.use_return = false;
    std::vector<AblationResult> results;
    for (const auto& [name, config] : variants) {
        auto state = make_explorer_state(config);
        explore(state, config, opponent);
        std::mt19937_64 random(config.seed);
        AblationResult result;
        result.name = name;
        result.stats = state.stats;
        result.cells = state.archive.cells().size();
        result.archive_bytes = state.archive.serialize().size();
        std::set<std::vector<int>> strategies;
        double reach = 0.0;
        std::size_t measured = 0;
        for (const auto& [key, representatives] : state.archive.cells()) {
            const auto& features = key.second.features;
            strategies.insert({features[1], features[2], features[3], features[4]});
            if (measured < robust.max_records) {
                for (const auto& rate :
                     measure_reach(representatives.front(), config.learner, {opponent}, robust.trials, random))
                    reach += static_cast<double>(rate.successes) / std::max<std::uint64_t>(rate.attempts, 1);
                ++measured;
            }
        }
        result.strategies = strategies.size();
        result.reach_rate = measured == 0 ? 0.0 : reach / static_cast<double>(measured);
        const auto policy = name == "no_robustification"
                                ? MemoPolicy{}
                                : robustify(state.archive, config.learner, {opponent}, robust, random);
        result.tally = play_matches(policy, config.learner, opponent, games, max_plies, random);
        results.push_back(std::move(result));
    }
    return results;
}

} // namespace kadoka::memo
