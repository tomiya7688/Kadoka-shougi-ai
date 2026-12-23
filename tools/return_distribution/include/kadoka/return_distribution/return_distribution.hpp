#pragma once

/* {
  "責務": "局面の価値を平均値1つでなく結果の確率分布で表す純粋部分（分布の検査・平均・分散・混合）を提供する",
  "依存": "標準ライブラリのみ",
  "補足": "分布を学習するNN本体とCore接続は未実装（依存: 学習基盤 / Core、Issue #260）"
} */

#include <span>
#include <vector>

namespace kadoka::return_distribution {

/* {
  "責務": "ReturnDistribution: 結果の値（support）ごとの確率（probabilities）を持つ離散の結果分布",
  "処理": "support[i] の値が確率 probabilities[i] で起こる。確率は非負で合計1",
  "フィールド": {
    "support": "結果の値の列（例: 勝ち=+1・引き分け=0・負け=-1、または区間の代表値）。有限値",
    "probabilities": "support と同じ長さの確率の列。各要素は0以上の有限値で、合計は1（許容誤差 1e-9）"
  },
  "補足": "混合では成分の support が一致している必要がある"
} */
struct ReturnDistribution {
    std::vector<double> support;
    std::vector<double> probabilities;
};

/* {
  "責務": "validate_distribution: 結果分布が非負・合計1・有限値・同じ長さの列であることを検査する",
  "処理": "1: 列が空でないかと長さが一致するかを確かめる 2: support と確率が有限かを確かめる 3: 確率が非負かを確かめる 4: 確率の合計が1に許容誤差内で一致するかを確かめる",
  "引数": "distribution: 検査する結果分布",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件に合わない場合は invalid_argument"
} */
void validate_distribution(const ReturnDistribution& distribution);

/* {
  "責務": "make_win_draw_loss: 勝ち・引き分け・負けの確率から、support を +1・0・-1 とする結果分布を作る",
  "処理": "1: 三つの確率で分布を組み立てる 2: validate_distribution で検査する",
  "引数": "win: 勝ちの確率 draw: 引き分けの確率 loss: 負けの確率",
  "戻り値": "作った結果分布（support は +1, 0, -1 の順）",
  "副作用": "なし",
  "エラー": "確率が負・非有限・合計が1でなければ invalid_argument"
} */
ReturnDistribution make_win_draw_loss(double win, double draw, double loss);

/* {
  "責務": "mean: 結果分布の平均値（期待値）を求める",
  "処理": "1: 分布を検査する 2: sum(probabilities[i] * support[i]) を求める",
  "引数": "distribution: 結果分布",
  "戻り値": "平均値",
  "副作用": "なし",
  "エラー": "分布が不正なら invalid_argument"
} */
double mean(const ReturnDistribution& distribution);

/* {
  "責務": "variance: 結果分布の分散（母分散）を求める",
  "処理": "1: 分布を検査する 2: 平均値を求める 3: sum(probabilities[i] * (support[i] - 平均)^2) を求める",
  "引数": "distribution: 結果分布",
  "戻り値": "分散（0以上）",
  "副作用": "なし",
  "エラー": "分布が不正なら invalid_argument"
} */
double variance(const ReturnDistribution& distribution);

/* {
  "責務": "mix: 同じ support を持つ結果分布を重みつきで混ぜ、1つの結果分布を作る",
  "処理": "1: 成分と重みが同じ個数で空でないかを確かめる 2: 重みが非負・有限で合計1（許容誤差 1e-9）かを確かめる 3: 各成分を検査し support が全て一致するかを確かめる 4: 確率を重みつき和で求める 5: 結果を検査する",
  "引数": "components: 混ぜる結果分布の列 weights: 成分ごとの重みの列",
  "戻り値": "混合した結果分布",
  "副作用": "なし",
  "エラー": "個数の不一致・重みの不正・support の不一致・成分の不正は invalid_argument",
  "補足": "混合の平均値は成分の平均値の重みつき和に一致する（数学的な性質）"
} */
ReturnDistribution mix(std::span<const ReturnDistribution> components, std::span<const double> weights);

} // namespace kadoka::return_distribution
