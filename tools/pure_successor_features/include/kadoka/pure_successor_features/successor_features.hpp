#pragma once

// {
//   責務: [Successor Features と GPI（Generalized Policy Improvement）の純粋な価値計算を提供する。学習本体と Core 接続は含まない（Issue #259。依存: 学習基盤 / Core は未実装）],
//   依存: [標準ライブラリのみ]
// }

#include <cstddef>
#include <vector>

namespace kadoka::pure_successor_features {

/* {
  "責務": { "FeatureVector": "後継特徴量 ψ と課題重み w を表す実数ベクトル" },
  "補足": ["要素はすべて有限値でなければならない（検査は各関数で行う）"]
} */
using FeatureVector = std::vector<double>;

/* {
  "責務": { "GpiChoice": "GPI で選んだ行動と、その根拠（方策番号・価値）を保持する" },
  "フィールド": {
    "action_index": "選ばれた行動の番号（行動列の添字）",
    "policy_index": "価値を最大にした方策の番号（方策列の添字）",
    "value": "選ばれた組の価値 w · ψ"
  },
  "補足": ["同点は行動番号が小さい方を選び、同じ行動なら方策番号が小さい方を選ぶ"]
} */
struct GpiChoice {
    std::size_t action_index = 0;
    std::size_t policy_index = 0;
    double value = 0.0;
};

/* {
  "責務": { "task_value": "後継特徴量 ψ と課題重み w の内積を、その課題での価値として返す" },
  "処理": [
    "ψ と w が空でなく、次元が等しいことを確認する",
    "両方の全要素が有限であることを確認する",
    "要素ごとの積を先頭から順に加算する"
  ],
  "引数": {
    "successor_feature": "後継特徴量 ψ(s,a)",
    "task_weight": "課題重み w（報酬の係数）"
  },
  "戻り値": { "value": "内積 w · ψ" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "ψ か w が空、次元が違う、または非有限の要素を含む" }
} */
double task_value(const FeatureVector& successor_feature, const FeatureVector& task_weight);

/* {
  "責務": { "select_gpi_action": "複数方策の後継特徴量から、課題重みのもとで価値が最大の行動と方策を選ぶ（GPI）" },
  "処理": [
    "方策が1つ以上あり、各方策の行動数が等しく1以上であることを確認する",
    "全 ψ と w が同じ次元で、全要素が有限であることを確認する",
    "行動を番号順、各行動の中で方策を番号順に走査し、task_value が厳密に大きい組だけで更新する"
  ],
  "引数": {
    "successor_features_by_policy": "[方策][行動] の順に並んだ後継特徴量 ψ^{π_i}(s,a)",
    "task_weight": "課題重み w（報酬の係数）"
  },
  "戻り値": { "choice": "選ばれた行動番号・方策番号・価値" },
  "副作用": { "なし": "" },
  "エラー": { "std::invalid_argument": "方策または行動が空、行動数が方策間で揃わない、次元が違う、または非有限の要素を含む" },
  "補足": [
    "同点は行動番号が小さい方、同じ行動なら方策番号が小さい方を選ぶ（決定的な順）",
    "価値の比較は浮動小数の厳密な比較で行う。近似の許容差は設けない",
    "学習・方策の生成・Core の合法手との接続は本関数の責務ではない（未実装。依存: 学習基盤 / Core）"
  ]
} */
GpiChoice select_gpi_action(const std::vector<std::vector<FeatureVector>>& successor_features_by_policy,
                            const FeatureVector& task_weight);

} // namespace kadoka::pure_successor_features
