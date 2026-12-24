#include "kadoka/information_gain/information_gain_engine.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::information_gain {

namespace {

// 時間上限を確認する間隔（ノード数）。時刻の取得を毎ノードでは行わない
constexpr std::uint64_t kClockCheckInterval = 256;

/* {
  "責務": { "SearchBudget": "1回の根手探索で使うノード数と時間の上限を保持する" },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか"
  }
} */
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

/* {
  "責務": { "negamax": "固定深さのminimaxで局面の手番側の評価を求める（αβ剪定なし）" },
  "処理": [
    "上限に達していれば打ち切る",
    "ノードを数え、時間上限は一定間隔で確認する",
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
  "戻り値": { "score": "手番側の視点の評価値。予算切れの時は値が無意味なので budget.exhausted を見る" },
  "副作用": "budget.nodes と budget.exhausted を書き換える",
  "補足": ["tabu の同名関数と同じ仕様。共通化は別Issueで扱う（#555）"]
} */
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

/* {
  "責務": { "make_info": "探索の結果を人間向けの1行の説明にする" },
  "引数": {
    "options": "探索の設定",
    "result": "情報獲得優先度の探索の結果",
    "fallback": "合法fallbackを返したか"
  },
  "戻り値": { "info": "1行の説明" },
  "処理": ["設定・評価回数・停止理由を連結する。評価が無い時は stop=fallback とする"]
} */
std::string make_info(const InformationGainPriorityOptions& options, const SearchResult& result, bool fallback) {
    std::string stop = "expansion_limit";
    if (fallback) {
        stop = "fallback";
    } else if (result.stop == StopReason::BudgetExhausted || result.stop == StopReason::Cancelled) {
        stop = "budget_exhausted";
    }
    return std::string("information_gain_priority_search max_expansions=") + std::to_string(options.max_expansions) +
           " expansions=" + std::to_string(result.expansions) + " stop=" + stop;
}

} // namespace

/* {
  "責務": { "settings_fingerprint": "設定の版を識別する文字列を作る（設定とモデル版の識別、#555）" },
  "引数": { "options": "識別する探索の設定" },
  "戻り値": { "fingerprint": "\"igp-settings-v1:\" に続けて設定の FNV-1a 64bit の16進数16桁を付けた文字列" },
  "処理": [
    "各フィールドを固定の書式で1行に並べる（小数は %.17g で桁を固定する）",
    "その行の各バイトを FNV-1a 64bit で畳み込む"
  ],
  "副作用": "なし",
  "エラー": "なし"
} */
std::string settings_fingerprint(const InformationGainPriorityOptions& options) {
    // 小数の桁を固定して、同じ値が常に同じ文字列になるようにする
    char prior[64];
    std::snprintf(prior, sizeof(prior), "%.17g", options.prior_variance);
    const std::string canonical = "max_expansions=" + std::to_string(options.max_expansions) +
                                  ";minimax_depth=" + std::to_string(options.minimax_depth) +
                                  ";default_node_limit=" + std::to_string(options.default_node_limit) +
                                  ";prior_variance=" + prior;

    // FNV-1a 64bit（オフセット基底とプライムは標準の値）。処理系に依存しない
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char byte : canonical) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }

    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
    return std::string("igp-settings-v1:") + hex;
}

/* {
  "責務": { "InformationGainPrioritySearchEngine": "探索の設定を保持して探索器を作る" },
  "引数": { "options": "探索の設定" },
  "戻り値": { "engine": "作った探索器" },
  "副作用": "なし",
  "エラー": "minimax_depth が1未満、default_node_limit が1未満、prior_variance が0以下または有限でない時は std::invalid_argument"
} */
InformationGainPrioritySearchEngine::InformationGainPrioritySearchEngine(InformationGainPriorityOptions options)
    : options_(options) {
    if (options_.minimax_depth < 1) {
        throw std::invalid_argument("minimax_depth must be at least 1");
    }
    if (options_.default_node_limit < 1) {
        throw std::invalid_argument("default_node_limit must be at least 1");
    }
    if (!std::isfinite(options_.prior_variance) || options_.prior_variance <= 0.0) {
        throw std::invalid_argument("prior_variance must be a positive finite value");
    }
}

/* {
  "責務": { "name": "Engine の表示名（識別子）を返す" },
  "戻り値": { "name": "information_gain_priority_search" },
  "副作用": "なし",
  "エラー": "なし"
} */
std::string InformationGainPrioritySearchEngine::name() const {
    return kInformationGainPriorityId;
}

/* {
  "責務": { "search": "局面の根手を情報獲得優先度の探索で選ぶ" },
  "処理": [
    "合法手を生成し、無ければ詰み相当の結果を返す",
    "根手ごとに固定深さminimaxの評価を、ノード上限と時間上限の内で行う（評価済みの根手は値を使い回す）",
    "run_search で評価先を選ばせ、評価が得られた根手のうち最大値を返す",
    "評価が1つも得られなければ合法手の先頭を返す（合法fallback）"
  ],
  "引数": {
    "position": "探索する局面（変更しない）",
    "limits": "探索の制限（node_limit・time_limit・depth_limit）"
  },
  "戻り値": { "result": "合法手・評価値（手番側の視点）・ノード数・深さ・説明" },
  "副作用": "なし（局面は変更しない）",
  "エラー": "なし"
} */
shogi::SearchResult InformationGainPrioritySearchEngine::search(const shogi::Position& position,
                                                                const shogi::SearchLimits& limits) {
    shogi::SearchResult out;
    const auto root_moves = shogi::generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = "information_gain_priority_search no_legal_moves";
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

    // 根手ごとの統計の初期値。費用は1回の評価を1とする（暫定 #555）
    std::vector<CandidateStats> candidates(root_moves.size());
    for (CandidateStats& candidate : candidates) {
        candidate.variance = options_.prior_variance;
        candidate.cost = 1.0;
    }

    // 評価済みの根手の値。同じ根手は同じ局面なので決定的に同じ値になり、再評価せず使い回す
    std::vector<std::optional<int>> scores(root_moves.size());
    const SampleFunction sample = [&](std::size_t index) -> std::optional<double> {
        if (scores[index]) {
            return static_cast<double>(*scores[index]);
        }
        const shogi::Position child = position.after_move(root_moves[index]);
        const int value = -negamax(child, depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            return std::nullopt;
        }
        scores[index] = value;
        return static_cast<double>(value);
    };

    SearchConfig config;
    config.budget = static_cast<double>(options_.max_expansions);
    config.max_expansions = options_.max_expansions;
    config.prior_variance = options_.prior_variance;
    const SearchResult result = run_search(candidates, config, sample);

    // 評価が得られた根手のうち評価値が最大のもの（同点は合法手の順序が小さい方）
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (scores[i] && (!best || *scores[i] > *scores[*best])) {
            best = i;
        }
    }

    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(depth);
    if (best) {
        out.best_move = root_moves[*best];
        out.score_cp = *scores[*best];
        out.info = make_info(options_, result, false);
    } else {
        // 評価が1つも得られなかった時は、合法手の先頭を返す（合法fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = make_info(options_, result, true);
    }
    return out;
}

} // namespace kadoka::information_gain
