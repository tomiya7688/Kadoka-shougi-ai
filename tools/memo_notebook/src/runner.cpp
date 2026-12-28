#include "internal.hpp"
#include "kadoka/best/manifest.hpp"
#include "kadoka/training/checkpoint_store.hpp"

#include <sstream>

namespace kadoka::memo {

std::string RandomOpponent::version() const {
    return "random.v1";
}

shogi::Move RandomOpponent::reply(const shogi::Position&, const std::vector<shogi::Move>& legal, std::mt19937_64& rng) {
    return legal[detail::uniform_index(rng, legal.size())];
}

std::string GreedyOpponent::version() const {
    return "greedy.v1";
}

shogi::Move GreedyOpponent::reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                  std::mt19937_64& rng) {
    return legal[detail::greedy_index(position, legal, rng)];
}

std::string EngineOpponent::version() const {
    return engine_.name();
}

shogi::Move EngineOpponent::reply(const shogi::Position& position, const std::vector<shogi::Move>& legal,
                                  std::mt19937_64&) {
    const std::string wanted = shogi::move_to_usi(engine_.search(position, limits_).best_move);
    for (const shogi::Move& move : legal) {
        if (shogi::move_to_usi(move) == wanted) {
            return move;
        }
    }
    return legal.front();
}

std::string_view variant_name(Variant variant) noexcept {
    constexpr std::string_view names[] = {"full",       "random_search", "novelty_only",
                                          "no_archive", "no_return",     "no_robustification"};
    return names[static_cast<std::size_t>(variant)];
}

std::string RunnerConfig::hash() const {
    return best::compute_config_hash({{"initial_sfen", initial_sfen},
                                      {"seed", std::to_string(seed)},
                                      {"explore_depth", std::to_string(explore_depth)},
                                      {"max_path", std::to_string(max_path)},
                                      {"exploration_bias", detail::real_text(exploration_bias)},
                                      {"variant", std::string(variant_name(variant))},
                                      {"max_cells", std::to_string(limits.max_cells)},
                                      {"max_representatives", std::to_string(limits.max_representatives)},
                                      {"abstraction", std::to_string(kAbstractionVersion)}});
}

MemoRunner::MemoRunner(RunnerConfig config, Opponent* opponent)
    : config_(std::move(config)), opponent_(opponent), archive_(config_.limits), rng_(config_.seed) {
    if (config_.explore_depth == 0 || config_.max_path == 0) {
        throw std::invalid_argument("memo: exploration depth and path limit must be positive");
    }
    const Replay root = replay_moves(config_.initial_sfen, {});
    CellRecord record;
    record.coarse_key = make_cell_key(root.positions.back()).text();
    record.exact_history_key = root.exact_history_key;
    record.initial_sfen = config_.initial_sfen;
    record.snapshot_sfen = root.positions.back().to_sfen();
    record.frontier_count = shogi::generate_legal_moves(root.positions.back()).size();
    record.provenance = "root";
    archive_.add(std::move(record));
}

MemoRunner::Node MemoRunner::select() {
    const bool from_start = config_.variant == Variant::random_search || config_.variant == Variant::no_archive;
    if (config_.variant == Variant::no_return) {
        // 戻らずに直前の終点から続ける。上限や終局では開始局面へ戻る
        return cursor_;
    }
    if (from_start) {
        return Node{{}, "", stats_.iterations % 2 == 0};
    }
    // 再訪価値に比例して cell を選ぶ
    std::vector<std::pair<const std::string*, double>> weights;
    double total = 0.0;
    for (const auto& [key, cell] : archive_.cells()) {
        const auto& r = cell.representatives.front();
        double weight = 1.0 / std::sqrt(1.0 + static_cast<double>(cell.visits + r.visits));
        if (config_.variant != Variant::novelty_only) {
            // 未踏の応答が多い、勝てた、到達しやすい、費用が小さい cell を優先する
            const double reach = r.return_attempts == 0 ? 1.0
                                                        : static_cast<double>(r.return_successes + 1) /
                                                              static_cast<double>(r.return_attempts + 1);
            weight *= (r.frontier_count > 0 ? 1.0 : 0.25) * (r.outcome == Outcome::win    ? 1.5
                                                             : r.outcome == Outcome::loss ? 0.5
                                                                                          : 1.0);
            weight *= (0.5 + 0.5 * reach) / (1.0 + static_cast<double>(r.moves_usi.size()) / 100.0);
        }
        total += weight;
        weights.emplace_back(&key, total);
    }
    const double target = detail::uniform_unit(rng_) * total;
    const std::string* chosen = weights.back().first;
    for (const auto& [key, cumulative] : weights) {
        if (target < cumulative) {
            chosen = key;
            break;
        }
    }
    Cell* cell = archive_.find(*chosen);
    CellRecord& record = cell->representatives[detail::uniform_index(rng_, cell->representatives.size())];
    ++record.visits;
    ++stats_.restore_attempts;
    (void)restore_record(record); // 不一致は例外で止める
    ++stats_.restore_successes;
    Node node{record.moves_usi, record.coarse_key, record.explorer_black};
    if (node.moves.empty()) {
        node.explorer_black = stats_.iterations % 2 == 0; // root は先後を交互に探索する
    }
    return node;
}

void MemoRunner::explore(const Node& start) {
    Replay replay = replay_moves(config_.initial_sfen, start.moves);
    shogi::ai_package::FullMovePathHistory history{replay.positions.front().to_sfen()};
    for (std::size_t i = 0; i < start.moves.size(); ++i) {
        history.record(start.moves[i], replay.positions[i + 1].to_sfen());
    }
    std::vector<std::string> moves = start.moves;
    std::string parent = start.parent;
    const shogi::Color explorer = start.explorer_black ? shogi::Color::Black : shogi::Color::White;
    bool ended = detail::game_end(replay.positions).has_value();
    for (unsigned step = 0; step < config_.explore_depth && !ended && moves.size() < config_.max_path; ++step) {
        const shogi::Position& position = replay.positions.back();
        const auto legal = shogi::generate_legal_moves(position);
        shogi::Move move;
        if (opponent_ != nullptr && position.side_to_move() != explorer) {
            move = opponent_->reply(position, legal, rng_);
        } else if (config_.variant != Variant::random_search && detail::uniform_unit(rng_) < config_.exploration_bias) {
            move = legal[detail::greedy_index(position, legal, rng_)];
        } else {
            move = legal[detail::uniform_index(rng_, legal.size())];
        }
        moves.push_back(shogi::move_to_usi(move));
        replay.positions.push_back(position.after_move(move));
        const shogi::Position& next = replay.positions.back();
        history.record(moves.back(), next.to_sfen());
        ++stats_.env_steps;
        ++stats_.visited;

        CellRecord record;
        record.coarse_key = make_cell_key(next).text();
        record.exact_history_key = history.identity();
        record.initial_sfen = config_.initial_sfen;
        record.moves_usi = moves;
        record.snapshot_sfen = next.to_sfen();
        record.parent = parent;
        record.explorer_black = start.explorer_black;
        record.cost = stats_.env_steps;
        record.reach_class = opponent_ == nullptr ? ReachClass::cooperative : ReachClass::untested;
        record.opponent_policy_version = opponent_ == nullptr ? "" : opponent_->version();
        record.provenance = std::string(variant_name(config_.variant)) + ":seed=" + std::to_string(config_.seed);
        if (const auto end = detail::game_end(replay.positions)) {
            ended = true;
            record.outcome = !end->has_value() ? Outcome::draw : **end == explorer ? Outcome::win : Outcome::loss;
        } else {
            record.frontier_count = shogi::generate_legal_moves(next).size();
        }
        const Cell* existing = archive_.find(record.coarse_key);
        record.novelty = existing == nullptr ? 1.0 : 1.0 / (1.0 + static_cast<double>(existing->visits));
        stats_.new_cells += existing == nullptr ? 1 : 0;
        parent = record.coarse_key;
        if (!archive_.add(std::move(record))) {
            ++stats_.duplicates;
        }
    }
    cursor_ = ended || moves.size() >= config_.max_path ? Node{{}, "", !start.explorer_black}
                                                        : Node{moves, parent, start.explorer_black};
}

void MemoRunner::run(std::uint64_t step_budget) {
    const std::uint64_t limit = stats_.env_steps + step_budget;
    while (stats_.env_steps < limit) {
        const std::uint64_t before = stats_.env_steps;
        Node node = select();
        // 予算を超えないように最後の探索を短くする
        const unsigned depth = config_.explore_depth;
        config_.explore_depth = static_cast<unsigned>(std::min<std::uint64_t>(depth, limit - stats_.env_steps));
        explore(node);
        config_.explore_depth = depth;
        ++stats_.iterations;
        // 開始局面が終局で1手も進めない場合は止める
        if (stats_.env_steps == before && node.moves.empty()) {
            break;
        }
    }
}

std::size_t MemoRunner::add_seed(const std::vector<std::string>& moves_usi, const std::string& provenance) {
    const Replay replay = replay_moves(config_.initial_sfen, moves_usi);
    shogi::ai_package::FullMovePathHistory history{replay.positions.front().to_sfen()};
    std::size_t kept = 0;
    std::string parent;
    for (std::size_t i = 0; i < moves_usi.size(); ++i) {
        const shogi::Position& next = replay.positions[i + 1];
        history.record(moves_usi[i], next.to_sfen());
        CellRecord record;
        record.coarse_key = make_cell_key(next).text();
        record.exact_history_key = history.identity();
        record.initial_sfen = config_.initial_sfen;
        record.moves_usi.assign(moves_usi.begin(), moves_usi.begin() + static_cast<std::ptrdiff_t>(i + 1));
        record.snapshot_sfen = next.to_sfen();
        record.parent = parent;
        record.explorer_black = replay.positions.front().side_to_move() == shogi::Color::Black;
        record.source = Source::external_seed;
        record.provenance = provenance;
        record.frontier_count = shogi::generate_legal_moves(next).size();
        parent = record.coarse_key;
        kept += archive_.add(std::move(record)) ? 1 : 0;
    }
    return kept;
}

void MemoRunner::save_checkpoint(const std::filesystem::path& path, const std::string& policy_bytes) const {
    training::CheckpointState state;
    state.epoch = stats_.iterations;
    state.step = stats_.env_steps;
    state.weights.assign(policy_bytes.begin(), policy_bytes.end());
    const std::string archive = archive_.serialize();
    state.optimizer_state.assign(archive.begin(), archive.end());
    std::ostringstream rng;
    rng << rng_;
    const std::string rng_text = rng.str();
    state.rng_state.assign(rng_text.begin(), rng_text.end());
    std::string cursor;
    for (std::uint64_t value :
         {stats_.visited, stats_.new_cells, stats_.duplicates, stats_.restore_attempts, stats_.restore_successes,
          std::uint64_t{cursor_.explorer_black}, std::uint64_t{cursor_.moves.size()}}) {
        detail::put(cursor, std::to_string(value));
    }
    detail::put(cursor, cursor_.parent);
    for (const std::string& move : cursor_.moves) {
        detail::put(cursor, move);
    }
    state.dataset_cursor.assign(cursor.begin(), cursor.end());
    state.training_config_hash = config_.hash();
    state.dataset_version = "memo-abstraction-v" + std::to_string(kAbstractionVersion);
    training::save_checkpoint(path, state);
}

std::string MemoRunner::load_checkpoint(const std::filesystem::path& path) {
    const auto state =
        training::load_checkpoint(path, {config_.hash(), "memo-abstraction-v" + std::to_string(kAbstractionVersion)});
    MemoArchive archive =
        MemoArchive::deserialize(std::string(state.optimizer_state.begin(), state.optimizer_state.end()));
    std::istringstream rng(std::string(state.rng_state.begin(), state.rng_state.end()));
    std::mt19937_64 restored;
    if (!(rng >> restored)) {
        throw std::runtime_error("memo: broken rng state");
    }
    const std::string cursor_bytes(state.dataset_cursor.begin(), state.dataset_cursor.end());
    detail::Reader in{cursor_bytes};
    RunnerStats stats;
    stats.iterations = state.epoch;
    stats.env_steps = state.step;
    stats.visited = in.number();
    stats.new_cells = in.number();
    stats.duplicates = in.number();
    stats.restore_attempts = in.number();
    stats.restore_successes = in.number();
    Node cursor;
    cursor.explorer_black = in.number() != 0;
    const std::uint64_t moves = in.number();
    cursor.parent = in.text();
    for (std::uint64_t i = 0; i < moves; ++i) {
        cursor.moves.push_back(in.text());
    }
    // すべて読めた後に反映し、失敗時は元の状態を保つ
    archive_ = std::move(archive);
    rng_ = restored;
    stats_ = stats;
    cursor_ = std::move(cursor);
    return std::string(state.weights.begin(), state.weights.end());
}

namespace {

/*
{
  "責務": { "wilson": "到達率の Wilson 95%区間を書き込む" },
  "引数": { "report": "trials と successes を持つ集計" }
}
*/
void wilson(ReachReport& report) {
    if (report.trials == 0) {
        report.wilson_low = 0.0;
        report.wilson_high = 1.0;
        return;
    }
    constexpr double z = 1.96;
    const double n = static_cast<double>(report.trials);
    const double p = static_cast<double>(report.successes) / n;
    const double denominator = 1.0 + z * z / n;
    const double center = (p + z * z / (2 * n)) / denominator;
    const double half = z * std::sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / denominator;
    report.wilson_low = std::max(0.0, center - half);
    report.wilson_high = std::min(1.0, center + half);
}

/*
{
  "責務": { "distance": "2つの粗い鍵の特徴の差" },
  "引数": { "a": "鍵", "b": "鍵" },
  "戻り値": { "distance": "特徴ごとの差の合計" }
}
*/
int distance(const CellKey& a, const CellKey& b) {
    int total = 0;
    for (std::size_t i = 0; i < a.features.size(); ++i) {
        total += std::abs(static_cast<int>(a.features[i]) - static_cast<int>(b.features[i]));
    }
    return total;
}

} // namespace

ReachReport measure_reach(const CellRecord& record, Opponent& opponent, unsigned trials, std::uint64_t seed) {
    const Replay target = restore_record(record);
    const CellKey goal = make_cell_key(target.positions.back());
    const shogi::Color explorer = record.explorer_black ? shogi::Color::Black : shogi::Color::White;
    std::mt19937_64 rng(seed);
    ReachReport report;
    for (unsigned trial = 0; trial < trials; ++trial) {
        std::vector<shogi::Position> positions{target.positions.front()};
        bool deviated = false;
        bool reached = make_cell_key(positions.back()) == goal && record.moves_usi.empty();
        // 経路より少し長く指して、外れた後の回復も数える
        const std::size_t limit = record.moves_usi.empty() ? 0 : record.moves_usi.size() + 4; // 仮の値（#441）
        for (std::size_t ply = 0; ply < limit && !reached && !detail::game_end(positions); ++ply) {
            const shogi::Position& position = positions.back();
            const auto legal = shogi::generate_legal_moves(position);
            const auto planned =
                ply < record.moves_usi.size() ? shogi::move_from_usi(position, record.moves_usi[ply]) : std::nullopt;
            shogi::Move move;
            if (position.side_to_move() != explorer) {
                move = opponent.reply(position, legal, rng);
                deviated = deviated || (planned && shogi::move_to_usi(move) != record.moves_usi[ply]);
            } else if (planned) {
                move = *planned;
            } else {
                int best = -1;
                for (const shogi::Move& candidate : legal) {
                    const int d = distance(make_cell_key(position.after_move(candidate)), goal);
                    if (best < 0 || d < best) {
                        best = d;
                        move = candidate;
                    }
                }
            }
            positions.push_back(position.after_move(move));
            reached = make_cell_key(positions.back()) == goal;
        }
        ++report.trials;
        report.successes += reached ? 1 : 0;
        report.deviated += deviated ? 1 : 0;
        report.recovered += deviated && reached ? 1 : 0;
    }
    wilson(report);
    return report;
}

std::map<std::string, ReachReport> robustify(MemoArchive& archive, const std::vector<Opponent*>& opponents,
                                             unsigned trials, std::uint64_t seed, double robust_threshold) {
    if (opponents.empty() || trials == 0) {
        throw std::invalid_argument("memo: robustification needs opponents and trials");
    }
    std::map<std::string, ReachReport> totals;
    std::vector<std::string> keys;
    for (const auto& entry : archive.cells()) {
        keys.push_back(entry.first);
    }
    for (const std::string& key : keys) {
        for (CellRecord& record : archive.find(key)->representatives) {
            double sum = 0.0;
            std::size_t passed = 0;
            for (Opponent* opponent : opponents) {
                const ReachReport one = measure_reach(record, *opponent, trials, seed);
                const double rate = static_cast<double>(one.successes) / static_cast<double>(one.trials);
                sum += rate;
                passed += rate >= robust_threshold ? 1 : 0;
                record.return_attempts += one.trials;
                record.return_successes += one.successes;
                ReachReport& total = totals[opponent->version()];
                total.trials += one.trials;
                total.successes += one.successes;
                total.deviated += one.deviated;
                total.recovered += one.recovered;
                wilson(total);
            }
            record.robustness = sum / static_cast<double>(opponents.size());
            // どの相手にも届かない経路は、相手の協力が必要な共同到達経路のままにする
            record.reach_class = passed == opponents.size() ? ReachClass::robust
                                 : passed > 0               ? ReachClass::opponent_specific
                                                            : ReachClass::cooperative;
        }
    }
    return totals;
}

std::vector<AblationRow> run_ablation(const RunnerConfig& config, std::uint64_t step_budget, Opponent& opponent,
                                      unsigned trials, unsigned games) {
    std::vector<AblationRow> rows;
    for (Variant variant : {Variant::full, Variant::random_search, Variant::novelty_only, Variant::no_archive,
                            Variant::no_return, Variant::no_robustification}) {
        RunnerConfig one = config;
        one.variant = variant;
        MemoRunner runner{one, &opponent};
        runner.run(step_budget);
        AblationRow row;
        row.variant = variant;
        // 到達率は全構成で測る。no_robustification は複製で測り、方策の重みへ反映しない
        MemoArchive measured = runner.archive();
        MemoArchive& target = variant == Variant::no_robustification ? measured : runner.archive();
        for (const auto& entry : robustify(target, {&opponent}, trials, one.seed)) {
            row.transfer_rate = static_cast<double>(entry.second.successes) / static_cast<double>(entry.second.trials);
        }
        const MemoPolicy policy = MemoPolicy::clone_from(runner.archive());
        const MatchTally tally = play_match(policy, opponent, games, one.seed);
        const RunnerStats& stats = runner.stats();
        row.exploration_steps = stats.env_steps;
        row.evaluation_games = tally.games;
        row.cells = runner.archive().cells().size();
        row.bytes = runner.archive().serialize().size();
        std::set<std::string> openings;
        for (const auto& [key, cell] : runner.archive().cells()) {
            for (const CellRecord& record : cell.representatives) {
                ++row.records;
                std::string opening;
                for (std::size_t i = 0; i < std::min<std::size_t>(4, record.moves_usi.size()); ++i) {
                    opening += record.moves_usi[i] + " ";
                }
                openings.insert(opening);
            }
        }
        const double visited = static_cast<double>(std::max<std::uint64_t>(stats.visited, 1));
        row.new_cell_rate = static_cast<double>(stats.new_cells) / visited;
        row.duplicate_rate = static_cast<double>(stats.duplicates) / visited;
        row.restore_success_rate = stats.restore_attempts == 0 ? 0.0
                                                               : static_cast<double>(stats.restore_successes) /
                                                                     static_cast<double>(stats.restore_attempts);
        row.diversity = static_cast<double>(openings.size()) / static_cast<double>(row.records);
        row.win_rate = tally.games == 0 ? 0.0
                                        : (static_cast<double>(tally.wins) + 0.5 * static_cast<double>(tally.draws)) /
                                              static_cast<double>(tally.games);
        rows.push_back(row);
    }
    return rows;
}

} // namespace kadoka::memo
