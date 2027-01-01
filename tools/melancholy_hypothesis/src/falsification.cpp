#include "kadoka/melancholy/falsification.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace kadoka::melancholy {

namespace {

/*
{
  "責務": { "is_unit_interval": "値が [0,1] の閉区間で有限かを判定する" },
  "引数": { "value": "判定する値" },
  "戻り値": { "ok": "有限で [0,1] に入るなら true" },
  "副作用": ["なし"]
}
*/
bool is_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} /* namespace */

/*
{
  "責務": { "falsification_value": "反証検査1つの価値 FalsificationValue(H,T) を計算する（#418）" },
  "処理": [
    "確率・信念が [0,1]、影響が 0 以上で有限、コストが 0 より大きく有限かを検査する",
    "P(反証) * DecisionImpact * Confidence / TestCost を返す"
  ],
  "引数": {
    "falsify_probability": "反証確率の見積もり",
    "decision_impact": "決定への影響度",
    "confidence": "現在の信念",
    "test_cost": "検査コスト"
  },
  "戻り値": { "value": "反証検査の価値" },
  "エラー": { "std::invalid_argument": "いずれかの引数が有効範囲の外" },
  "副作用": ["なし"]
}
*/
double falsification_value(double falsify_probability, double decision_impact, double confidence, double test_cost) {
    if (!is_unit_interval(falsify_probability)) {
        throw std::invalid_argument("反証確率は [0,1] である必要があります（#418）");
    }
    if (!std::isfinite(decision_impact) || decision_impact < 0.0) {
        throw std::invalid_argument("決定への影響度は 0 以上の有限値である必要があります（#418）");
    }
    if (!is_unit_interval(confidence)) {
        throw std::invalid_argument("信念は [0,1] である必要があります（#418）");
    }
    if (!std::isfinite(test_cost) || !(test_cost > 0.0)) {
        throw std::invalid_argument("検査コストは 0 より大きい有限値である必要があります（#418）");
    }
    return falsify_probability * decision_impact * confidence / test_cost;
}

/*
{
  "責務": { "split_compute_budget": "総計算量を比率に従って5つの役割へ整数で割り当てる（#418）" },
  "処理": [
    "各比率が [0,1] で有限かを検査し、合計が 1 から 1e-9 以内かを検査する",
    "各役割の床値を取り、残りを小数部の大きい順（同じなら先の役割）に1ずつ配る"
  ],
  "引数": {
    "total": "配分する総計算量",
    "ratios": "5つの役割の比率"
  },
  "戻り値": { "budget": "合計が total に一致する割り当て" },
  "エラー": { "std::invalid_argument": "比率が不正" },
  "副作用": ["なし"]
}
*/
ComputeBudget split_compute_budget(std::uint64_t total, const ComputeSplitRatios& ratios) {
    const std::array<double, 5> shares = {ratios.generation, ratios.support, ratios.falsification, ratios.alternatives,
                                          ratios.synthesis};
    double sum = 0.0;
    for (const double share : shares) {
        if (!is_unit_interval(share)) {
            throw std::invalid_argument("計算予算の比率は [0,1] の有限値である必要があります（#418）");
        }
        sum += share;
    }
    if (std::fabs(sum - 1.0) > 1e-9) {
        throw std::invalid_argument("計算予算の比率の合計は 1 である必要があります（#418）");
    }

    std::array<std::uint64_t, 5> amounts{};
    std::array<double, 5> fractions{};
    std::uint64_t assigned = 0;
    for (std::size_t index = 0; index < shares.size(); ++index) {
        const double exact = static_cast<double>(total) * shares[index];
        const double floor_value = std::floor(exact);
        amounts[index] = static_cast<std::uint64_t>(floor_value);
        fractions[index] = exact - floor_value;
        assigned += amounts[index];
    }

    // 最大剰余法: 不足分を小数部の大きい役割から1ずつ配る。同点は添字の小さい方を優先する
    std::array<std::size_t, 5> order{0, 1, 2, 3, 4};
    std::stable_sort(order.begin(), order.end(),
                     [&fractions](std::size_t left, std::size_t right) { return fractions[left] > fractions[right]; });
    for (std::size_t position = 0; assigned < total && position < order.size(); ++position) {
        amounts[order[position]] += 1;
        ++assigned;
    }
    // 浮動小数の誤差で不足が残る場合に備え、残りは先頭の役割へ配る
    if (assigned < total) {
        amounts[0] += total - assigned;
    }

    ComputeBudget budget;
    budget.generation = amounts[0];
    budget.support = amounts[1];
    budget.falsification = amounts[2];
    budget.alternatives = amounts[3];
    budget.synthesis = amounts[4];
    budget.total = total;
    return budget;
}

} /* namespace kadoka::melancholy */
