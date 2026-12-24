#include "kadoka/merry_slime/budget_plan.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace kadoka::merry_slime {
namespace {

// {
//   責務: [validate_request: 予算要求の値が有限・非負で、予約が残り以下であることを検査する],
//   処理: [1: 時間が有限かつ非負か確かめる] [2: 予約時間が残り時間以下か確かめる] [3: 予約ノード数が残りノード数以下か確かめる],
//   引数: [request: 予算要求],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な値なら invalid_argument]
// }
void validate_request(const BudgetRequest& request) {
    if (!std::isfinite(request.remaining_ms) || request.remaining_ms < 0.0)
        throw std::invalid_argument("remaining_ms must be finite and non-negative");
    if (!std::isfinite(request.reserve_ms) || request.reserve_ms < 0.0)
        throw std::invalid_argument("reserve_ms must be finite and non-negative");
    if (request.reserve_ms > request.remaining_ms)
        throw std::invalid_argument("reserve_ms must not exceed remaining_ms");
    if (request.reserve_nodes > request.remaining_nodes)
        throw std::invalid_argument("reserve_nodes must not exceed remaining_nodes");
}

// {
//   責務: [validate_experts_and_weights: 専門AIの宣言と配分の重みを検査する],
//   処理: [1: 個数の一致を確かめる] [2: 識別子の空・重複と取消可能性を確かめる] [3: 重みが有限かつ正かを確かめる],
//   引数: [experts: 専門AIの宣言列] [weights: 配分の重み],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [不正な宣言や重みなら invalid_argument]
// }
void validate_experts_and_weights(std::span<const ExpertSpec> experts, std::span<const double> weights) {
    if (experts.size() != weights.size())
        throw std::invalid_argument("weights must have the same length as experts");
    std::unordered_set<std::string> seen;
    for (const ExpertSpec& expert : experts) {
        if (expert.id.empty())
            throw std::invalid_argument("expert id must not be empty");
        if (!seen.insert(expert.id).second)
            throw std::invalid_argument("expert id must be unique");
        if (!expert.cancellable)
            throw std::invalid_argument("expert must be cancellable to receive a budget");
    }
    for (const double weight : weights) {
        if (!std::isfinite(weight) || weight <= 0.0)
            throw std::invalid_argument("budget weight must be finite and positive");
    }
}

} // namespace

// {
//   責務: [plan_expert_budget: 残り予算から最終確定分を予約し、残りを重みに比例して専門AIへ配分する],
//   処理: [1: 予算要求を検査する] [2: 専門AIと重みを検査する] [3: 残り時間から予約を引き、重みの比で各専門AIへ割る]
//         [4: 残りノード数から予約を引き、重みの比で割って小数を切り捨てる],
//   引数: [request: 予算要求] [experts: 専門AIの宣言列] [weights: 配分の重み],
//   戻り値: [plan: 割り当てと予約],
//   副作用: [なし],
//   エラー: [不正な入力は invalid_argument]
// }
BudgetPlan plan_expert_budget(const BudgetRequest& request, std::span<const ExpertSpec> experts,
                              std::span<const double> weights) {
    validate_request(request);
    validate_experts_and_weights(experts, weights);

    double weight_sum = 0.0;
    for (const double weight : weights)
        weight_sum += weight;

    const double available_ms = request.remaining_ms - request.reserve_ms;
    const long double available_nodes = static_cast<long double>(request.remaining_nodes - request.reserve_nodes);

    BudgetPlan plan;
    plan.reserve_ms = request.reserve_ms;
    plan.reserve_nodes = request.reserve_nodes;
    plan.shares.reserve(experts.size());
    for (std::size_t i = 0; i < experts.size(); ++i) {
        const double ratio = weights[i] / weight_sum;
        ExpertShare share;
        share.expert_id = experts[i].id;
        share.time_ms = available_ms * ratio;
        // 小数の切り捨てにより、ノードの合計は残りを超えない。
        share.nodes = static_cast<std::uint64_t>(std::floor(available_nodes * static_cast<long double>(ratio)));
        plan.shares.push_back(share);
    }
    return plan;
}

} // namespace kadoka::merry_slime
