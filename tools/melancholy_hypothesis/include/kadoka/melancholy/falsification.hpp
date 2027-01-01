#pragma once

/*
{
  "責務": "どこか物憂げな少女（#418）の反証検査の価値（FalsificationValue）と、計算予算の配分（ComputeSplit）を提供する",
  "依存": "標準ライブラリのみ。盤面・探索・Engine には依存しない"
}
*/

#include <cstdint>

namespace kadoka::melancholy {

/*
{
  "責務": { "ComputeSplitRatios": "1手の計算予算を5つの役割へ分ける比率を保持する（#418）" },
  "フィールド": {
    "generation": "仮説（#418）の生成に使う比率。[0,1]",
    "support": "支持の検査に使う比率。[0,1]",
    "falsification": "反証の検査に使う比率。[0,1]",
    "alternatives": "代替仮説（#418）の生成に使う比率。[0,1]",
    "synthesis": "最終的な決定の合成に使う比率。[0,1]"
  },
  "補足": [
    "既定値の 0.15 / 0.20 / 0.35 / 0.10 / 0.20 は #418 の例示値であり、実測後に調整する（自動 tuning 対象）",
    "5 つの比率の合計は 1 でなければならない"
  ]
}
*/
struct ComputeSplitRatios {
    double generation = 0.15;    /* #418 例示値（実測後に調整） */
    double support = 0.20;       /* #418 例示値（実測後に調整） */
    double falsification = 0.35; /* #418 例示値（実測後に調整） */
    double alternatives = 0.10;  /* #418 例示値（実測後に調整） */
    double synthesis = 0.20;     /* #418 例示値（実測後に調整） */
};

/*
{
  "責務": { "ComputeBudget": "計算予算を5つの役割へ整数で割り当てた結果を保持する（#418）" },
  "フィールド": {
    "generation": "仮説（#418）の生成に割り当てた計算量",
    "support": "支持の検査に割り当てた計算量",
    "falsification": "反証の検査に割り当てた計算量",
    "alternatives": "代替仮説（#418）の生成に割り当てた計算量",
    "synthesis": "最終的な決定の合成に割り当てた計算量",
    "total": "割り当ての合計。配分前の総量と一致する"
  }
}
*/
struct ComputeBudget {
    std::uint64_t generation = 0;
    std::uint64_t support = 0;
    std::uint64_t falsification = 0;
    std::uint64_t alternatives = 0;
    std::uint64_t synthesis = 0;
    std::uint64_t total = 0;
};

/*
{
  "責務": { "falsification_value": "反証検査1つの価値 FalsificationValue(H,T) = P(反証) * DecisionImpact * Confidence / TestCost を計算する（#418）" },
  "処理": [
    "各引数が有効な範囲にあるかを検査する",
    "P(反証) * DecisionImpact * Confidence を TestCost で割る"
  ],
  "引数": {
    "falsify_probability": "検査が仮説（#418）を反証する確率の見積もり。[0,1]",
    "decision_impact": "仮説（#418）が決定を変える度合い。0 以上で有限",
    "confidence": "仮説（#418）の現在の信念。[0,1]",
    "test_cost": "検査の計算コスト。0 より大きく有限"
  },
  "戻り値": { "value": "反証検査の価値。0 以上" },
  "エラー": { "std::invalid_argument": "いずれかの引数が有効範囲の外" },
  "副作用": ["なし"],
  "補足": ["確率の見積もりは検査結果の実測ではなく入力として受け取る。厳密な事後確率と呼ばない"]
}
*/
double falsification_value(double falsify_probability, double decision_impact, double confidence, double test_cost);

/*
{
  "責務": { "split_compute_budget": "総計算量を比率に従って5つの役割へ整数で割り当てる（#418）" },
  "処理": [
    "比率が [0,1] で有限か、合計が 1 に近いかを検査する",
    "各役割の床値を取り、残りを小数部の大きい順に1ずつ配る。同じ小数部は先の役割を優先する"
  ],
  "引数": {
    "total": "配分する総計算量",
    "ratios": "5つの役割の比率"
  },
  "戻り値": { "budget": "合計が total に一致する割り当て" },
  "エラー": { "std::invalid_argument": "比率が [0,1] の外、有限でない、または合計が 1 から 1e-9 を超えて外れる" },
  "副作用": ["なし"]
}
*/
ComputeBudget split_compute_budget(std::uint64_t total, const ComputeSplitRatios& ratios);

} /* namespace kadoka::melancholy */
