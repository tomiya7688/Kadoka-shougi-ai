#include "kadoka/diffusearch/experiment.hpp"

#include "kadoka/diffusearch/diffusearch_engine.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <atomic>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace kadoka::shogi::diffusearch {

namespace {

/*
{
  "責務": { "next_value": "splitmix64 で再現できる乱数を 1 つ進める" },
  "引数": { "state": "更新される状態" },
  "戻り値": { "value": "乱数値" }
}
*/
std::uint64_t next_value(std::uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/*
{
  "責務": { "random_opening": "開始局面から seed 付きの合法手で数手進めた局面を作る" },
  "引数": { "plies": "手数", "state": "乱数状態" },
  "戻り値": { "history": "開始局面から到達局面までの履歴。終局の手前で打ち切る" }
}
*/
std::vector<Position> random_opening(std::uint32_t plies, std::uint64_t& state) {
    std::vector<Position> history{Position::startpos()};
    for (std::uint32_t ply = 0; ply < plies; ++ply) {
        const std::vector<Move> legal = generate_legal_moves(history.back());
        if (legal.empty()) {
            break;
        }
        const Position next = history.back().after_move(legal[next_value(state) % legal.size()]);
        if (adjudicate_terminal_position(next).status != TerminalPositionStatus::Ongoing) {
            break;
        }
        history.push_back(next);
    }
    return history;
}

} // namespace

/*
{
  "責務": { "run_ablation_sweep": "条件を順に評価する" },
  "引数": { "model": "モデル", "records": "系列", "indices": "添字", "passes": "順伝播回数", "seed": "seed" },
  "戻り値": { "rows": "条件ごとの結果" }
}
*/
std::vector<AblationRow> run_ablation_sweep(const DiffusionModel& model, std::span<const SequenceRecord> records,
                                            std::span<const std::size_t> indices, std::span<const std::uint32_t> passes,
                                            std::uint64_t seed) {
    struct Condition {
        const char* name;
        FutureAblation ablation;
        ConsistencyMode consistency;
        std::uint32_t samples;
    };
    static constexpr Condition kConditions[] = {
        {"pure", FutureAblation::None, ConsistencyMode::None, 1},
        {"block_future", FutureAblation::BlockFuture, ConsistencyMode::None, 1},
        {"shuffle_future", FutureAblation::ShuffleFuture, ConsistencyMode::None, 1},
        {"constrained", FutureAblation::None, ConsistencyMode::ConstrainedDenoise, 1},
        {"replay_repair", FutureAblation::None, ConsistencyMode::ReplayRepair, 1},
        {"average3", FutureAblation::None, ConsistencyMode::None, 3},
        {"rerank3", FutureAblation::None, ConsistencyMode::Rerank, 3},
    };
    std::vector<AblationRow> rows;
    for (const std::uint32_t count : passes) {
        for (const Condition& condition : kConditions) {
            AblationRow row;
            row.name = condition.name;
            row.config.passes = count;
            row.config.samples = condition.samples;
            row.config.seed = seed;
            row.config.ablation = condition.ablation;
            row.config.consistency = condition.consistency;
            if (count == 0) {
                throw std::invalid_argument("diffusearch sweep passes must be at least 1");
            }
            row.metrics = evaluate_records(model, records, indices, row.config);
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

/*
{
  "責務": { "generate_self_play_records": "自己対局して系列を作る" },
  "引数": { "model": "モデル", "inference": "推論の設定", "options": "生成の設定" },
  "戻り値": { "records": "系列" }
}
*/
std::vector<SequenceRecord> generate_self_play_records(const DiffusionModel& model, const InferenceConfig& inference,
                                                       const SelfPlayOptions& options) {
    const FutureLayout layout = model.config().layout;
    const std::atomic<bool> never{false};
    std::vector<SequenceRecord> records;
    for (std::uint32_t game = 0; game < options.games; ++game) {
        std::uint64_t rng = options.seed * 1000003ULL + game;
        std::vector<Position> path = random_opening(options.opening_random_plies, rng);
        const std::size_t first = path.size() - 1;
        std::vector<Move> played;
        // 開始のランダム手は記録しないが、履歴には含める
        for (std::size_t index = 0; index < first; ++index) {
            for (const Move& move : generate_legal_moves(path[index])) {
                if (detail::same_position(path[index].after_move(move), path[index + 1])) {
                    played.push_back(move);
                    break;
                }
            }
        }
        const std::size_t recorded_from = played.size();
        std::optional<Color> winner;
        while (played.size() - recorded_from < options.max_plies) {
            if (adjudicate_terminal_position(path.back()).status != TerminalPositionStatus::Ongoing) {
                // 手番側が詰まされた終局だけを勝敗にする
                if (generate_legal_moves(path.back()).empty()) {
                    winner = path.back().side_to_move() == Color::Black ? Color::White : Color::Black;
                }
                break;
            }
            if (adjudicate_repetition(path).status != RepetitionStatus::None) {
                break;
            }
            const DenoiseOutcome outcome = run_denoise(model, path.back(), path, SearchLimits{}, inference, never);
            if (outcome.legal_moves.empty()) {
                break;
            }
            double draw = static_cast<double>(next_value(rng) >> 11) / 9007199254740992.0;
            std::size_t pick = outcome.best_index;
            for (std::size_t index = 0; index < outcome.root_probs.size(); ++index) {
                draw -= outcome.root_probs[index];
                if (draw < 0.0) {
                    pick = index;
                    break;
                }
            }
            played.push_back(outcome.legal_moves[pick]);
            path.push_back(path.back().after_move(played.back()));
        }
        for (std::size_t index = recorded_from; index < played.size(); ++index) {
            const Position& root = path[index];
            SequenceRecord meta;
            meta.game_id = "selfplay-" + std::to_string(options.seed) + "-" + std::to_string(game);
            meta.ply = static_cast<std::uint32_t>(index);
            meta.source = DataSource::SelfPlay;
            meta.teacher_id = model.fingerprint();
            meta.teacher_budget =
                "passes=" + std::to_string(inference.passes) + ";samples=" + std::to_string(inference.samples);
            meta.synthetic = true;
            meta.history = encode_history(std::span<const Move>(played.data(), index));
            if (winner) {
                meta.teacher_score_cp = *winner == root.side_to_move() ? 2000 : -2000;
            }
            records.push_back(build_record_from_moves(
                root, std::span<const Move>(played.data() + index, played.size() - index), layout, meta));
        }
    }
    return records;
}

/*
{
  "責務": { "run_champion_generation": "fine-tuning と昇格判定を 1 世代行う" },
  "引数": { "champion": "Champion", "base_records": "追加の系列", "options": "設定" },
  "戻り値": { "result": "候補と判定" }
}
*/
ChampionRunResult run_champion_generation(const DiffusionModel& champion, std::span<const SequenceRecord> base_records,
                                          const ChampionRunOptions& options) {
    if (options.evaluation_openings == 0) {
        throw std::invalid_argument("diffusearch champion run needs evaluation openings");
    }
    std::vector<SequenceRecord> records = generate_self_play_records(champion, options.inference, options.self_play);
    ChampionRunResult result{champion};
    result.self_play_records = records.size();
    records.insert(records.end(), base_records.begin(), base_records.end());
    std::vector<std::size_t> indices(records.size());
    for (std::size_t index = 0; index < indices.size(); ++index) {
        indices[index] = index;
    }
    static_cast<void>(train_model(result.candidate, records, indices, options.train));

    DiffuSearchEngine champion_engine(std::make_shared<const DiffusionModel>(champion), options.inference);
    DiffuSearchEngine candidate_engine(std::make_shared<const DiffusionModel>(result.candidate), options.inference);
    runtime::MatchLimits limits;
    limits.max_plies = options.evaluation_max_plies;
    std::vector<best::MatchOutcome> champion_games;
    std::vector<best::MatchOutcome> candidate_games;
    // 学習の自己対局とは別の seed 系列から開始局面を作る
    std::uint64_t rng = options.self_play.seed ^ 0xA5A5A5A55A5A5A5AULL;
    for (std::uint32_t opening = 0; opening < options.evaluation_openings; ++opening) {
        const Position start = random_opening(options.self_play.opening_random_plies, rng).back();
        for (const bool candidate_black : {true, false}) {
            Engine& black = candidate_black ? candidate_engine : champion_engine;
            Engine& white = candidate_black ? champion_engine : candidate_engine;
            const runtime::MatchResult played = runtime::run_headless_match(black, white, start, limits);
            ++result.games;
            result.candidate_illegal += candidate_black ? played.black_illegal_outputs : played.white_illegal_outputs;
            league::GameResult outcome = league::GameResult::draw;
            if (played.outcome.result == runtime::GameResult::BlackWin) {
                outcome = league::GameResult::black_win;
            } else if (played.outcome.result == runtime::GameResult::WhiteWin) {
                outcome = league::GameResult::white_win;
            }
            candidate_games.push_back({candidate_black, outcome});
            champion_games.push_back({!candidate_black, outcome});
        }
    }
    const std::string id(kDiffuSearchRegistryId);
    best::GateInput input;
    input.champion = best::tally_match_results({id, champion.fingerprint()}, champion_games, 1500.0);
    // 昇格ゲートは候補と公式の ID が別であることを要求する
    input.candidate =
        best::tally_match_results({id + "_candidate", result.candidate.fingerprint()}, candidate_games, 1500.0);
    input.thresholds = options.thresholds;
    input.policy = options.policy;
    result.gate = best::evaluate_champion_gate(input);
    result.promoted = result.candidate.fingerprint() != champion.fingerprint() && result.candidate_illegal == 0 &&
                      result.gate.decision && result.gate.decision->decision == best::GateDecisionKind::promote;
    return result;
}

/*
{
  "責務": { "export_policy_features": "方策と未来予測の特徴を作る" },
  "引数": { "model": "モデル", "history": "履歴", "inference": "推論の設定" },
  "戻り値": { "features": "特徴" },
  "エラー": { "std::invalid_argument": "history が空" }
}
*/
PolicyFeatures export_policy_features(const DiffusionModel& model, std::span<const Position> history,
                                      const InferenceConfig& inference) {
    if (history.empty()) {
        throw std::invalid_argument("diffusearch features need a history");
    }
    const std::atomic<bool> never{false};
    const DenoiseOutcome outcome = run_denoise(model, history.back(), history, SearchLimits{}, inference, never);
    PolicyFeatures features;
    features.model_fingerprint = model.fingerprint();
    features.moves = outcome.legal_moves;
    features.probabilities = outcome.root_probs;
    features.predicted_future = outcome.replay.moves;
    features.replay_legal_prefix = outcome.replay.legal_prefix;
    for (const double value : outcome.root_probs) {
        if (value > 0.0) {
            features.root_entropy -= value * std::log(value);
        }
    }
    return features;
}

} // namespace kadoka::shogi::diffusearch
