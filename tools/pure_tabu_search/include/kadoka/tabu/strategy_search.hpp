#pragma once

// {
//   責務: [「根手と、相手の全応手への条件付き応手」を解とする戦略探索（#542 の実験版）。局面に依存しない],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace kadoka::tabu {

/* {
  "責務": { "StrategyProblem": "戦略探索の対象（根手・応手・返し手の数と末端値）を与える" },
  "フィールド": {
    "root_count": "根手の数",
    "reply_count": "根手ごとの相手の応手の数。必ず1以上（応手が無い時は呼び出し側が1件の終局値にする）",
    "answer_count": "根手と応手ごとの返し手の数。必ず1以上（同上）",
    "leaf": "（根手, 応手, 返し手）の根の手番側の値。予算切れは nullopt",
    "related_roots": "現在の根手と構造が近い根手（同じ移動元・打つ駒・移動先など）の番号列"
  }
} */
struct StrategyProblem {
    std::size_t root_count = 0;
    std::function<std::size_t(std::size_t)> reply_count{};
    std::function<std::size_t(std::size_t, std::size_t)> answer_count{};
    std::function<std::optional<int>(std::size_t, std::size_t, std::size_t)> leaf{};
    std::function<std::vector<std::size_t>(std::size_t)> related_roots{};
};

/* {
  "責務": { "StrategyMode": "同じ解表現・評価器・予算で比べる探索の種類" },
  "値": { "RandomSampling": "戦略の非復元ランダム抽出（対照）", "LocalSearch": "構造的近傍のみ（tabuなし。対照）", "Tabu": "構造的近傍とtabu・aspiration・diversification" }
} */
enum class StrategyMode : std::uint8_t { RandomSampling, LocalSearch, Tabu };

/* {
  "責務": { "StrategyConfig": "戦略探索の設定を保持する" },
  "フィールド": {
    "mode": "探索の種類",
    "seed": "初期の返し手・近傍の順・抽出の乱数seed",
    "answer_neighbors": "1反復で試す、最悪応手への返し手の差し替えの数",
    "root_neighbors": "1反復で試す、構造が近い根手への移動の数",
    "tenure": "tabu にする反復数（Tabu のみ）",
    "stall_limit": "最良が更新されない反復がこの数に達したら、訪問の少ない根手へ移る（Tabu のみ）",
    "max_iterations": "反復の上限",
    "max_leaf_evaluations": "異なる末端の評価回数の上限",
    "time_up": "停止判定（空なら判定しない）"
  },
  "補足": ["既定値はすべて暫定値 #542"]
} */
struct StrategyConfig {
    StrategyMode mode = StrategyMode::Tabu;
    std::uint64_t seed = 0;
    std::size_t answer_neighbors = 4;        // 暫定値 #542
    std::size_t root_neighbors = 2;          // 暫定値 #542
    std::size_t tenure = 7;                  // 暫定値 #542
    std::size_t stall_limit = 12;            // 暫定値 #542
    std::size_t max_iterations = 2000;       // 暫定値 #542
    std::size_t max_leaf_evaluations = 4000; // 暫定値 #542
    std::function<bool()> time_up{};
};

/* {
  "責務": { "StrategyResult": "戦略探索の結果と比較用の計測値を保持する" },
  "フィールド": {
    "best_root": "全応手を評価し終えた戦略のうち、最悪値が最大の根手。1つも無ければ空",
    "best_value": "その戦略の最悪値（全応手に対する下限）。best_root が空なら0",
    "first_value": "最初に評価し終えた戦略の値（改善量の基準）",
    "iterations": "反復数",
    "leaf_evaluations": "異なる末端を評価した回数",
    "strategies": "評価し終えた戦略の延べ数",
    "revisits": "以前と同じ戦略を再び現在解にした（抽出では重複した）回数",
    "escapes": "現在解の値が下がった後に大域最良を更新した回数（局所最適からの脱出）",
    "diversifications": "停滞で根手を移した回数",
    "budget_exhausted": "末端の評価回数・時間の上限で止まったか"
  }
} */
struct StrategyResult {
    std::optional<std::size_t> best_root{};
    int best_value = 0;
    int first_value = 0;
    std::size_t iterations = 0;
    std::size_t leaf_evaluations = 0;
    std::size_t strategies = 0;
    std::size_t revisits = 0;
    std::size_t escapes = 0;
    std::size_t diversifications = 0;
    bool budget_exhausted = false;
};

/* {
  "責務": { "run_strategy_search": "戦略（根手と応手ごとの返し手）を探索し、最悪値が最大の根手を返す" },
  "処理": [
    "戦略の値は全応手の末端値の最小（相手の協力を前提にしない）。同じ値なら最小値を取る応手が少ない方を良いとする",
    "近傍は、現在解の最悪応手への返し手の差し替えと、構造が近い根手への移動",
    "Tabu は外した返し手と離れた根手を tenure 反復のあいだ禁止し、大域最良を超える手は禁止を解除する",
    "途中で予算が尽きた戦略は評価済みとして扱わない"
  ],
  "引数": { "problem": "探索対象", "config": "設定" },
  "戻り値": "結果と計測値",
  "エラー": { "std::invalid_argument": "answer_neighbors が0、または problem の関数が空の時" }
} */
[[nodiscard]] StrategyResult run_strategy_search(const StrategyProblem& problem, const StrategyConfig& config);

} // namespace kadoka::tabu
