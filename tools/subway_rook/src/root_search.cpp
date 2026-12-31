#include "kadoka/subway/root_search.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <vector>

namespace kadoka::shogi::subway {

namespace {

// 時間上限を確認する間隔（ノード数）
constexpr std::uint64_t kClockCheckInterval = 256;

/*
{
  "責務": { "SearchBudget": "1回の探索で使うノード数と時間の上限を保持する" },
  "フィールド": {
    "node_limit": "ノード数の上限",
    "nodes": "使ったノード数",
    "deadline": "時間上限の時刻（空なら時間制限なし）",
    "exhausted": "上限に達したか"
  }
}
*/
struct SearchBudget {
    std::uint64_t node_limit = 0;
    std::uint64_t nodes = 0;
    std::optional<std::chrono::steady_clock::time_point> deadline{};
    bool exhausted = false;
};

/*
{
  "責務": { "RootCandidate": "根手1つの評価を保持する" },
  "フィールド": {
    "move": "根手",
    "material": "固定深さ minimax による材料評価（手番側の視点）",
    "total": "路線の加点を足した評価（安全床の内側でだけ比べる）"
  }
}
*/
struct RootCandidate {
    Move move{};
    int material = 0;
    int total = 0;
};

/*
{
  "責務": { "negamax": "固定深さの minimax で局面の手番側の評価を求める（αβ剪定なし）" },
  "処理": [
    "予算を確かめ、ノードを数える",
    "合法手が無ければ詰み点、深さ0なら評価関数の値",
    "子の値の最大を返す。予算切れなら値は無意味なので budget.exhausted を見る"
  ],
  "引数": {
    "position": "局面",
    "depth": "残りの深さ",
    "ply": "根からの手数",
    "evaluator": "評価関数",
    "budget": "探索の予算"
  },
  "戻り値": { "score": "手番側の視点の評価値" }
}
*/
int negamax(const Position& position, int depth, int ply, const alpha_beta::Evaluator& evaluator,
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
    const auto moves = generate_legal_moves(position);
    if (moves.empty()) {
        return -alpha_beta::kMateScore + ply;
    }
    if (depth <= 0) {
        return evaluator.evaluate(position);
    }
    int best = -alpha_beta::kMateScore - 1;
    for (const Move& move : moves) {
        const Position child = position.after_move(move);
        const int score = -negamax(child, depth - 1, ply + 1, evaluator, budget);
        if (budget.exhausted) {
            return 0;
        }
        best = std::max(best, score);
    }
    return best;
}

} // namespace

/*
{
  "責務": { "select_with_safety_floor": "材料評価の安全床の内側で、加点が最大の根手を選ぶ" },
  "処理": [
    "合法手を生成し、無ければ詰みを返す",
    "各根手を minimax で評価する。予算切れの根手は捨てて止める",
    "安全床の内側の根手だけに bonus を足して最良を選ぶ",
    "評価が1つも終わらなければ合法手の先頭を返す"
  ],
  "引数": {
    "position": "局面",
    "limits": "探索の制限",
    "depth": "既定の深さ",
    "default_node_limit": "既定のノード上限",
    "margin_cp": "安全床の幅",
    "label": "info の先頭",
    "bonus": "加点の関数"
  },
  "戻り値": { "result": "探索結果" }
}
*/
SearchResult select_with_safety_floor(const Position& position, const SearchLimits& limits, int depth,
                                      std::int64_t default_node_limit, int margin_cp, const std::string& label,
                                      const std::function<int(const Position& child, const Move& move)>& bonus) {
    SearchResult out;
    const std::vector<Move> root_moves = generate_legal_moves(position);
    if (root_moves.empty()) {
        out.score_cp = -alpha_beta::kMateScore;
        out.info = label + " no_legal_moves";
        return out;
    }

    const int used_depth = limits.depth_limit ? static_cast<int>(*limits.depth_limit) : depth;
    SearchBudget budget;
    budget.node_limit = limits.node_limit ? *limits.node_limit : static_cast<std::uint64_t>(default_node_limit);
    if (limits.time_limit) {
        budget.deadline = std::chrono::steady_clock::now() + *limits.time_limit;
    }
    const alpha_beta::MaterialEvaluator evaluator;

    std::vector<RootCandidate> candidates;
    for (const Move& move : root_moves) {
        if (budget.exhausted) {
            break;
        }
        const Position child = position.after_move(move);
        const int material = -negamax(child, used_depth - 1, 1, evaluator, budget);
        if (budget.exhausted) {
            break;
        }
        candidates.push_back(RootCandidate{move, material, material});
    }
    out.nodes = budget.nodes;
    out.depth = static_cast<unsigned>(used_depth);

    if (candidates.empty()) {
        // 時間切れ・予算切れで1つも評価できない時は、合法手の先頭を返す（合法 fallback）
        out.best_move = root_moves.front();
        out.score_cp = 0;
        out.info = label + " depth=" + std::to_string(used_depth) + " stop=fallback";
        return out;
    }

    const int best_material =
        std::max_element(candidates.begin(), candidates.end(), [](const RootCandidate& lhs, const RootCandidate& rhs) {
            return lhs.material < rhs.material;
        })->material;

    std::optional<std::size_t> chosen;
    int chosen_bonus = 0;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        RootCandidate& candidate = candidates[index];
        if (candidate.material < best_material - margin_cp) {
            continue;
        }
        const int added = bonus(position.after_move(candidate.move), candidate.move);
        candidate.total = candidate.material + added;
        if (!chosen || candidate.total > candidates[*chosen].total) {
            chosen = index;
            chosen_bonus = added;
        }
    }

    const RootCandidate& picked = candidates[chosen.value_or(0)];
    out.best_move = picked.move;
    out.score_cp = picked.total;
    out.info = label + " depth=" + std::to_string(used_depth) + " best_material=" + std::to_string(best_material) +
               " candidates=" + std::to_string(candidates.size()) + " bonus=" + std::to_string(chosen_bonus) +
               " stop=" + (budget.exhausted ? std::string("budget_exhausted") : std::string("complete"));
    return out;
}

} // namespace kadoka::shogi::subway
