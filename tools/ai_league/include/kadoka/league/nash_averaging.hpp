#pragma once

/* {
  "責務": "Nash averaging の純粋計算（勝率行列から Nash weight・matchup vector・population contribution を求める）を提供する（Issue #239）",
  "依存": "標準ライブラリのみ（対局の実行・Elo/Glicko の更新・保存形式には依存しない）"
} */

#include <cstddef>
#include <vector>

namespace kadoka::league {

/* {
  "責務": "NashAveragingResult: Nash averaging の4つの値を別々のフィールドに保持する（Elo と混ぜない）",
  "フィールド": {
    "individual_rating": "入力された個体 rating（Elo/Glicko 等）をそのまま保持する。計算しない",
    "matchup_vector": "個体ごとの相性ベクトル。matchup_vector[i][j] は個体 i の j に対する中心化済みの得点（勝率 - 0.5）",
    "nash_weight": "個体ごとの Nash weight。総和は 1、Nash 均衡の混合戦略",
    "population_contribution": "個体ごとの population contribution。個体を除いたときに、残りの Nash 混合戦略が全個体に対して受ける最大の得点（中心化済み）の増加量"
  },
  "補足": "各値は添字が入力の個体順と対応する。保存の形式は本計算の対象外（未実装）"
} */
struct NashAveragingResult {
    std::vector<double> individual_rating;
    std::vector<std::vector<double>> matchup_vector;
    std::vector<double> nash_weight;
    std::vector<double> population_contribution;
};

/* {
  "責務": "solve_nash_weights: 反対称な利得行列（対称ゼロ和ゲーム）の Nash 均衡戦略を単体法の LP で求める",
  "処理": [
    "1: 利得に1を足して正の行列 B を作る",
    "2: max Σy s.t. By <= 1, y >= 0 を Bland 則つき単体法で解く",
    "3: x = y / Σy を Nash 均衡戦略とする"
  ],
  "引数": {"payoff": "n×n の反対称行列（payoff[i][j] = -payoff[j][i]、|payoff| <= 0.5、n >= 1）"},
  "戻り値": "長さ n の混合戦略（非負、総和 1）",
  "副作用": "なし",
  "エラー": "行列が正方でない・反対称でない・値が範囲外なら std::invalid_argument。数値的に解けない場合は std::runtime_error"
} */
[[nodiscard]] std::vector<double> solve_nash_weights(const std::vector<std::vector<double>>& payoff);

/* {
  "責務": "subgame_value_against_all: 部分集合 S の Nash 混合戦略が、全個体に対して受ける最大の得点を求める",
  "処理": [
    "1: S の部分行列で Nash 混合戦略を求める",
    "2: 全個体 k について Σ_{j∈S} x_j * A[k][j] を計算する",
    "3: その最大値を返す"
  ],
  "引数": {
    "payoff": "全個体の反対称な中心化済み利得行列",
    "subset": "個体添字の部分集合（空でなく、重複や範囲外のない一覧）"
  },
  "戻り値": "最大得点（中心化済み）",
  "副作用": "なし",
  "エラー": "subset が不正なら std::invalid_argument"
} */
[[nodiscard]] double subgame_value_against_all(const std::vector<std::vector<double>>& payoff,
                                               const std::vector<std::size_t>& subset);

/* {
  "責務": "evaluate_nash_averaging: 個体 rating と勝率行列から Nash averaging の4つの値を計算する",
  "処理": [
    "1: 勝率行列を検証し、中心化済みの利得行列 A = 勝率 - 0.5 を作る",
    "2: 全個体の Nash weight を求める",
    "3: 個体 i を除いた部分集合の subgame_value_against_all から population contribution を求める（全体の値との差）",
    "4: individual_rating と matchup_vector（A の行）を結果へ入れる"
  ],
  "引数": {
    "individual_rating": "個体 rating（入力と同じ順序。長さ n）",
    "win_rate": "n×n の勝率行列。win_rate[i][j] は個体 i が j に勝った割合（引き分けは 0.5 として数える）。全ての対に対局があり、win_rate[i][i] = 0.5、win_rate[i][j] + win_rate[j][i] = 1"
  },
  "戻り値": "4つの値を別々に保持する NashAveragingResult",
  "副作用": "なし",
  "エラー": "n < 2、行列や rating の大きさが不一致、値が [0, 1] 外・非有限、対称条件の違反はすべて std::invalid_argument"
} */
[[nodiscard]] NashAveragingResult evaluate_nash_averaging(const std::vector<double>& individual_rating,
                                                          const std::vector<std::vector<double>>& win_rate);

} // namespace kadoka::league
