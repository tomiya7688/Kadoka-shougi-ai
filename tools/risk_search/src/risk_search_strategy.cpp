#include "kadoka/risk_search/risk_search_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace kadoka::risk_search {
namespace {

// 切り上げの件数を求めるときに許す誤差（件数の単位）。
constexpr double kCountTolerance = 1e-9;

// {
//   責務: [require_finite: 応手の評価が全て有限であることを確かめる],
//   処理: [1: 各評価の有限性を検証する],
//   引数: [replies: 応手ごとの評価の列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [非有限の評価があればinvalid_argument]
// }
void require_finite(std::span<const double> replies) {
    for (const double value : replies) {
        if (!std::isfinite(value))
            throw std::invalid_argument("reply evaluation must be finite");
    }
}

} // namespace

std::string WorstCaseStrategy::name() const {
    return "worst_case";
}

std::optional<double> WorstCaseStrategy::aggregate(std::span<const double> replies) const {
    require_finite(replies);
    if (replies.empty())
        return std::nullopt;
    return *std::min_element(replies.begin(), replies.end());
}

CvarStrategy::CvarStrategy(const double alpha) : alpha_(alpha) {
    if (!std::isfinite(alpha) || alpha <= 0.0 || alpha > 1.0)
        throw std::invalid_argument("CVaR alpha must be finite and within (0, 1]");
}

std::string CvarStrategy::name() const {
    return "cvar";
}

std::optional<double> CvarStrategy::aggregate(std::span<const double> replies) const {
    require_finite(replies);
    if (replies.empty())
        return std::nullopt;
    std::vector<double> sorted(replies.begin(), replies.end());
    std::sort(sorted.begin(), sorted.end());
    // 悪い側の件数は alpha × 件数 を切り上げ、少なくとも1件にする。
    // 浮動小数の誤差（例: 0.07 × 100 = 7.000000000000001）で1件多くならないよう、わずかに小さく見て切り上げる。
    const auto count =
        static_cast<std::size_t>(std::ceil(alpha_ * static_cast<double>(sorted.size()) - kCountTolerance));
    const std::size_t worst = std::max<std::size_t>(count, 1);
    double total = 0.0;
    for (std::size_t i = 0; i < worst; ++i)
        total += sorted[i];
    return total / static_cast<double>(worst);
}

std::optional<std::size_t> select_safest(const RiskSearchStrategy& strategy,
                                         std::span<const std::span<const double>> replies_per_move) {
    std::optional<std::size_t> best;
    double best_value = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < replies_per_move.size(); ++i) {
        const auto value = strategy.aggregate(replies_per_move[i]);
        if (!value.has_value())
            continue;
        // 厳密に大きいときだけ更新するので、同点は先の候補が残る。
        if (!best || *value > best_value) {
            best = i;
            best_value = *value;
        }
    }
    return best;
}

} // namespace kadoka::risk_search
