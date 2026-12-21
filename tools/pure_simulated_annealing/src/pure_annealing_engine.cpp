#include "kadoka/annealing/pure_annealing_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::annealing {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

// {
//   責務: [SearchBudget: 1回の根手探索で使うノード数と時間の上限を保持する],
//   フィールド: [node_limit: ノード数の上限] [nodes: 使ったノード数] [deadline: 時間上限の時刻（空なら時間制限なし）] [exhausted: 上限に達したか]
// }
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

// {
//   責務: [negamax: 固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）],
//   処理: [1: 上限に達していれば打ち切る] [2: ノードを数える] [3: 合法手が無ければ詰み点] [4: 深さ0なら評価関数の値]
//   [5: 子の値の最大を返す],
//   引数: [position: 局面] [depth: 残りの深さ] [ply: 根からの手数] [evaluator: 評価関数] [budget: 探索の予算],
//   戻り値: [score: 手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る],
//   副作用: [budget.nodes と budget.exhausted を書き換える],
//   エラー: [なし]
// }
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.nodes >= budget.node_limit) {
        budget.exhausted = true;
        return 0;
    }
    ++budget.nodes;
    if (budget.deadline && budget.nodes % kClockCheckInterval == 0 &&
        std::chrono::steady_clock::now() >= *budget.deadline) {
        budget.exhausted = true;
        return 0;
    }

    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }

    int best = -alpha_beta::kMateScore - 1;
    for (const auto& move : moves) {
        const shogi::Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        if (score > best) {
            best = score;
        }
    }
    return best;
}

// {
//   責務: [make_info: 探索の結果を人間向けの1行の説明にする],
//   引数: [options: 探索の設定] [result: Simulated Annealingの結果] [fallback: 合法fallbackを返したか],
//   戻り値: [info: 1行の説明],
//   処理: [1: 設定・反復数・評価数・初期温度・停止理由を連結する]
// }
std::string make_info(const PureAnnealingOptions& options, const AnnealingResult& result, bool fallback) {
    std::string stop = "iteration_limit";
    if (fallback) {
        stop = "fallback";
    } else if (result.stop == StopReason::BudgetExhausted) {
        stop = "budget_exhausted";
    } else if (result.stop == StopReason::SingleCandidate) {
        stop = "single_candidate";
    }
    std::size_t accepted = 0;
    for (const bool flag : result.accepted) {
        accepted += flag ? 1 : 0;
    }
    return std::string("pure_simulated_annealing seed=") + std::to_string(options.seed) +
           " initial_temperature=" + std::to_string(result.initial_temperature) +
           " cooling_rate=" + std::to_string(options.cooling_rate) +
           " iterations=" + std::to_string(result.iterations) + " accepted=" + std::to_string(accepted) +
           " evaluations=" + std::to_string(result.evaluations) + " stop=" + stop;
}

} // namespace

// {
//   責務: [PureAnnealingEngine: 探索の設定を保持して探索器を作る],
//   引数: [options: 探索の設定],
//   戻り値: [engine: 作った探索器],
//   副作用: [なし],
//   エラー: [cooling_rate が0から1の範囲外、initial_temperature が負、初期温度未指定で calibration_samples が0、minimax_depth が1未満、default_node_limit が1未満ならinvalid_argument]
// }
PureAnnealingEngine::PureAnnealingEngine(PureAnnealingOptions options) : options_(options) {
    if (!(options_.cooling_rate >= 0.0 && options_.cooling_rate <= 1.0)) {
        throw std::invalid_argument("cooling_rate must be in [0, 1]");
    }
    if (options_.initial_temperature &&
        (!std::isfinite(*options_.initial_temperature) || *options_.initial_temperature < 0.0)) {
        throw std::invalid_argument("initial_temperature must be finite and non-negative");
    }
    if (!options_.initial_temperature && options_.calibration_samples == 0) {
        throw std::invalid_argument("calibration_samples must be at least 1 when initial_temperature is unset");
    }
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
}

// {
//   責務: [name: Engineの表示名（Registry ID）を返す],
//   戻り値: [name: "pure_simulated_annealing"],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string PureAnnealingEngine::name() const {
    return kPureSimulatedAnnealingId;
}

// {
//   責務: [search: 局面の根手をSimulated Annealingで選ぶ],
//   処理: [1: 合法手を生成する] [2: 各根手の固定深さminimax評価を予算付きで行う] [3: run_simulated_annealingで最良を得る]
//   [4: 評価が無ければ最初の合法手を返す],
//   引数: [position: 探索する局面（変更しない）] [limits: 探索の制限],
//   戻り値: [result: 合法手・評価値・ノード数・深さ・説明],
//   副作用: [なし（局面は変更しない）],
//   エラー: [なし]
// }
shogi::SearchResult PureAnnealingEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_simulated_annealing no_legal_moves";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;

    AnnealingConfig config;
    config.seed = options_.seed;
    config.initial_temperature = options_.initial_temperature;
    config.cooling_rate = options_.cooling_rate;
    config.max_iterations = options_.max_iterations;
    config.calibration_samples = options_.calibration_samples;

    // 根手の評価。子の手番側の値を符号反転して根手の手番側の値にする
    const RootScorer scorer = [&](std::size_t index) -> std::optional<int> {
        const shogi::Position child = position.after_move(root_moves[index]);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            return std::nullopt;
        }
        return value;
    };

    const AnnealingResult result = run_simulated_annealing(root_moves.size(), config, scorer);
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (result.best_index) {
        out.best_move = root_moves[*result.best_index];
        out.score_cp = result.best_score;
        out.info = make_info(options_, result, false);
    } else {
        // 評価が1つも終わらなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(options_, result, true);
    }
    return out;
}

// {
//   責務: [make_pure_annealing_participant: Registryに登録する pure_simulated_annealing の競技個体を作る],
//   処理: [1: family・層・種別・モデル参照を設定する] [2: 既定設定の各hashを compute_config_hash で作る] [3: 個体のIDを計算する],
//   引数: [なし],
//   戻り値: [participant: 設定hashとIDを設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
kadoka::best::Participant make_pure_annealing_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureSimulatedAnnealingId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureSimulatedAnnealingId;
    participant.model_version = "v1";
    const PureAnnealingOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(defaults.seed)},
        {"initial_temperature", defaults.initial_temperature ? std::to_string(*defaults.initial_temperature) : "auto"},
        {"cooling_rate", std::to_string(defaults.cooling_rate)},
        {"max_iterations", std::to_string(defaults.max_iterations)},
        {"calibration_samples", std::to_string(defaults.calibration_samples)},
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::annealing
