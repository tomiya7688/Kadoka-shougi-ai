#include "kadoka/information_gain/pure_information_gain_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/information_gain/information_gain_priority.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::information_gain {

namespace {

/* {
  "責務": { "kClockCheckInterval": "時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない（#555）" }
} */
constexpr std::uint64_t kClockCheckInterval = 256;

/* {
  "責務": { "SearchBudget": "1回の根手探索で使うノード数・時間・取消旗の上限を保持する" },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限・取消に達したか",
    "cancel": "取消旗（空なら取消を見ない）"
  }
} */
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
    const std::atomic<bool>* cancel = nullptr;
};

/* {
  "責務": { "negamax": "固定深さの minimax で局面の手番側の評価を求める（αβ 剪定なし。Tabu Search #485 の同名関数と同じ規則）" },
  "処理": [
    "予算切れ・取消なら打ち切る",
    "ノードを数え、時間上限を一定間隔で確認する",
    "合法手が無ければ詰み点、深さ0なら評価関数の値を返す",
    "子の値の最大を返す"
  ],
  "引数": {
    "position": "局面",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数",
    "budget": "探索の予算"
  },
  "戻り値": { "score": "手番側の視点の評価値。予算切れ・取消の時は budget.exhausted を見る" },
  "副作用": ["budget.nodes と budget.exhausted を書き換える"],
  "例外": ["なし"]
} */
int negamax(const shogi::Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
            SearchBudget& budget) {
    if (budget.exhausted) {
        return 0;
    }
    if (budget.cancel && budget.cancel->load(std::memory_order_relaxed)) {
        budget.exhausted = true;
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

/* {
  "責務": { "stop_name": "停止理由を info に書く短い名前にする" },
  "引数": { "reason": "情報獲得探索の停止理由" },
  "戻り値": { "name": "停止理由の名前" },
  "例外": ["なし"]
} */
std::string stop_name(StopReason reason) {
    switch (reason) {
    case StopReason::BudgetExhausted:
        return "budget_exhausted";
    case StopReason::ExpansionLimit:
        return "expansion_limit";
    case StopReason::Cancelled:
        return "cancelled";
    case StopReason::NoCandidates:
        return "no_candidates";
    }
    return "unknown";
}

/* {
  "責務": { "make_info": "探索の結果を人間向けの1行の説明にする" },
  "引数": {
    "options": "探索の設定",
    "expansions": "評価の回数",
    "spent_cost": "使った計算費用",
    "stop": "停止理由の名前（評価が無い時は fallback）"
  },
  "戻り値": { "info": "1行の説明" },
  "例外": ["なし"]
} */
std::string make_info(const PureInformationGainOptions& options, std::size_t expansions, double spent_cost,
                      const std::string& stop) {
    return std::string("pure_information_gain_search max_expansions=") + std::to_string(options.max_expansions) +
           " budget=" + std::to_string(options.budget) + " expansions=" + std::to_string(expansions) +
           " spent_cost=" + std::to_string(spent_cost) +
           " selection=" + (options.uniform_selection ? "uniform" : "information_gain") + " stop=" + stop;
}

} // namespace

/* {
  "責務": { "PureInformationGainSearchEngine": "探索の設定を保持して探索器を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "副作用": ["なし"],
  "例外": { "std::invalid_argument": "max_expansions が0、予算が負か有限でない、事前分散が0以下、minimax_depth が1未満、default_node_limit が1未満の時" }
} */
PureInformationGainSearchEngine::PureInformationGainSearchEngine(PureInformationGainOptions options)
    : options_(options) {
    if (options_.max_expansions == 0) {
        throw std::invalid_argument("max_expansions must be at least 1");
    }
    if (!std::isfinite(options_.budget) || options_.budget < 0.0) {
        throw std::invalid_argument("budget must be a finite value of 0 or more");
    }
    if (!std::isfinite(options_.prior_variance) || options_.prior_variance <= 0.0) {
        throw std::invalid_argument("prior_variance must be a finite value greater than 0");
    }
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
}

/* {
  "責務": { "name": "Engine の表示名（Registry ID）を返す" },
  "戻り値": { "name": "pure_information_gain_search" },
  "副作用": ["なし"],
  "例外": ["なし"]
} */
std::string PureInformationGainSearchEngine::name() const {
    return kPureInformationGainSearchId;
}

/* {
  "責務": { "search": "局面の根手を情報獲得探索で選ぶ" },
  "処理": [
    "合法手を生成し、無ければ詰みの評価を返す",
    "根手ごとに、事前の平均を静的評価の符号反転、事前分散を prior_variance、費用を 1 とした候補を作る",
    "根手の評価を固定深さ minimax で行い、run_search に渡す。取消・時間・ノード上限は評価を捨てて止める",
    "評価が1つも終わらなければ最初の合法手を返す（合法 fallback）"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限（node_limit・time_limit・depth_limit）"
  },
  "戻り値": { "result": "合法手（無ければ空）・評価値（手番側の視点）・使ったノード数・深さ・停止理由の説明" },
  "副作用": ["なし（局面は変更しない）"],
  "例外": ["なし"]
} */
shogi::SearchResult PureInformationGainSearchEngine::search(const shogi::Position& position,
                                                            const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "pure_information_gain_search no_legal_moves";
        return out;
    }

    const int depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : options_.minimax_depth;
    SearchBudget budget;
    budget.node_limit =
        limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(options_.default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    budget.cancel = &cancel_requested_;
    const alpha_beta::MaterialEvaluator evaluator;

    // 事前の平均は静的評価（根手の手番側の視点へ符号反転）。未訪問の根手はこの値で比べる（#555 の既定）
    std::vector<CandidateStats> candidates;
    candidates.reserve(root_moves.size());
    for (const auto& move : root_moves) {
        const shogi::Position child = position.after_move(move);
        CandidateStats stats;
        stats.mean = -static_cast<double>(evaluator.evaluate(child));
        stats.variance = options_.prior_variance;
        stats.visits = 0;
        stats.cost = 1.0;
        candidates.push_back(stats);
    }

    SearchConfig config;
    config.budget = options_.budget;
    config.max_expansions = options_.max_expansions;
    config.prior_variance = options_.prior_variance;
    // 除去 ablation（#555）の切替。既定は情報獲得の項を使う本来の手法
    config.selection = options_.uniform_selection ? SelectionRule::Uniform : SelectionRule::InformationGain;

    // 根手の評価。子の手番側の値を符号反転して根手の手番側の値にする。上限・取消に達したら nullopt
    const SampleFunction sample = [&](std::size_t index) -> std::optional<double> {
        const shogi::Position child = position.after_move(root_moves[index]);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            return std::nullopt;
        }
        return static_cast<double>(value);
    };

    const SearchResult result = run_search(std::move(candidates), config, sample);
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (result.expansions == 0 || !result.best_index) {
        // 評価が1つも終わらなかった時は、合法手の先頭を返す（合法 fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(options_, result.expansions, result.spent_cost, "fallback");
        return out;
    }

    out.best_move = root_moves[*result.best_index];
    const double clamped = std::clamp(result.best_mean, -static_cast<double>(alpha_beta::kMateScore),
                                      static_cast<double>(alpha_beta::kMateScore));
    out.score_cp = static_cast<std::int32_t>(std::lround(clamped));
    out.info = make_info(options_, result.expansions, result.spent_cost, stop_name(result.stop));
    return out;
}

/* {
  "責務": { "request_cancel": "進行中・次回の探索を取り消す旗を立てる" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": ["取消旗を立てる。clear_cancel まで残る"],
  "例外": ["なし"]
} */
void PureInformationGainSearchEngine::request_cancel() noexcept {
    cancel_requested_.store(true, std::memory_order_relaxed);
}

/* {
  "責務": { "clear_cancel": "取消旗を下ろす" },
  "引数": { "なし": "" },
  "戻り値": { "なし": "" },
  "副作用": ["取消旗を下ろす"],
  "例外": ["なし"]
} */
void PureInformationGainSearchEngine::clear_cancel() noexcept {
    cancel_requested_.store(false, std::memory_order_relaxed);
}

/* {
  "責務": { "cancel_requested": "取消旗が立っているかを返す" },
  "戻り値": { "requested": "取消旗が立っていれば true" },
  "副作用": ["なし"],
  "例外": ["なし"]
} */
bool PureInformationGainSearchEngine::cancel_requested() const noexcept {
    return cancel_requested_.load(std::memory_order_relaxed);
}

/* {
  "責務": { "make_pure_information_gain_participant": "Registry に登録する pure_information_gain_search の競技個体を作る" },
  "処理": [
    "family・層・種別・モデル参照を設定する",
    "既定設定の各 hash を compute_config_hash で作る",
    "個体の ID を計算する"
  ],
  "引数": { "なし": "" },
  "戻り値": { "participant": "設定 hash と ID を設定した個体" },
  "副作用": ["なし"],
  "例外": ["なし"]
} */
kadoka::best::Participant make_pure_information_gain_participant() {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kPureInformationGainSearchId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kPureInformationGainSearchId;
    participant.model_version = "v1";
    const PureInformationGainOptions defaults;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"max_expansions", std::to_string(defaults.max_expansions)},
        {"budget", std::to_string(defaults.budget)},
        {"prior_variance", std::to_string(defaults.prior_variance)},
        {"minimax_depth", std::to_string(defaults.minimax_depth)},
        {"default_node_limit", std::to_string(defaults.default_node_limit)},
        {"uniform_selection", defaults.uniform_selection ? "true" : "false"},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::information_gain
