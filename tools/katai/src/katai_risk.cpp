#include "kadoka/katai/katai_risk.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::katai {

namespace {

// {
//   責務: [require_range: 効用の範囲が有効で、値がその範囲に入ることを確かめる],
//   処理: [1: 値・上限・下限が有限かを検査する] [2: 上限が下限より大きいかを検査する]
//         [3: 値が [下限 - 1e-12, 上限 + 1e-12] に入るかを検査する],
//   引数: [value: 確かめる効用] [best: 効用の上限] [worst: 効用の下限],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 値が非有限、範囲が不正、または値が範囲外の場合]
// }
void require_range(const double value, const double best, const double worst) {
    if (!std::isfinite(value) || !std::isfinite(best) || !std::isfinite(worst))
        throw std::invalid_argument("効用と範囲は有限の値である必要があります");
    if (!(best > worst))
        throw std::invalid_argument("効用の上限は下限より大きい必要があります");
    constexpr double tolerance = 1e-12; // 集約時の浮動小数の丸め誤差だけを許す数値上の許容差
    if (value < worst - tolerance || value > best + tolerance)
        throw std::invalid_argument("効用が範囲 [worst, best] の外にあります");
}

} // namespace

// {
//   責務: [utility_to_risk: 集約済みの応手効用を、符号を反転して [0, 1] の危険度へ正規化する],
//   処理: [1: 効用と範囲を検査する] [2: (best - 効用) / (best - worst) を求める] [3: [0, 1] に収める],
//   引数: [aggregated_utility: 集約後の効用] [best_utility: 効用の上限] [worst_utility: 効用の下限],
//   戻り値: [risk: 危険度],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 不正な範囲、非有限、範囲外の効用]
// }
double utility_to_risk(const double aggregated_utility, const double best_utility, const double worst_utility) {
    require_range(aggregated_utility, best_utility, worst_utility);
    const double risk = (best_utility - aggregated_utility) / (best_utility - worst_utility);
    return std::clamp(risk, 0.0, 1.0);
}

// {
//   責務: [risk_from_replies: 応手ごとの効用を戦略で集約し、危険度（[0, 1]）を返す],
//   処理: [1: 各応手の効用を検査する] [2: strategy で集約する] [3: 結果が無ければ nullopt] [4: 危険度へ変換する],
//   引数: [strategy: 危険度の方式] [replies: 応手ごとの効用] [best_utility: 効用の上限] [worst_utility: 効用の下限],
//   戻り値: [risk: 危険度。応手が無ければ nullopt],
//   副作用: [なし],
//   エラー: [std::invalid_argument: 不正な範囲、非有限、範囲外の効用]
// }
std::optional<double> risk_from_replies(const risk_search::RiskSearchStrategy& strategy,
                                        std::span<const double> replies, const double best_utility,
                                        const double worst_utility) {
    for (const double reply : replies)
        require_range(reply, best_utility, worst_utility);
    const std::optional<double> aggregated = strategy.aggregate(replies);
    if (!aggregated)
        return std::nullopt;
    return utility_to_risk(*aggregated, best_utility, worst_utility);
}

} // namespace kadoka::katai
