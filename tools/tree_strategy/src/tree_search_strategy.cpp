#include "kadoka/tree_strategy/tree_search_strategy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace kadoka::tree_strategy {
namespace {

// {
//   責務: [require_finite_nonnegative: 値が0以上の有限値であることを確かめる],
//   処理: [1: 有限性と非負を検証する],
//   引数: [value: 検査する値] [message: エラーの内容],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [条件を満たさなければinvalid_argument]
// }
void require_finite_nonnegative(const double value, const char* message) {
    if (!std::isfinite(value) || value < 0.0)
        throw std::invalid_argument(message);
}

// {
//   責務: [validate_children: 全ての子の事前確率を検証する],
//   処理: [1: 各子の事前確率を有限かつ非負か確かめる],
//   引数: [children: 子ノードの統計],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [事前確率が不正ならinvalid_argument]
// }
void validate_children(std::span<const ChildStats> children) {
    for (const auto& child : children)
        require_finite_nonnegative(child.prior, "prior must be finite and non-negative");
}

// {
//   責務: [best_index: スコアが最大の添字を返す（同点は先の添字）],
//   処理: [1: 各子のスコアを計算する] [2: 厳密に大きいときだけ更新する],
//   引数: [children: 子ノードの統計] [score_of: 添字から見たスコアを返す関数],
//   戻り値: [index: 最大の添字。子が無ければ nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
template <typename ScoreFn>
std::optional<std::size_t> best_index(std::span<const ChildStats> children, ScoreFn score_of) {
    std::optional<std::size_t> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < children.size(); ++i) {
        const double score = score_of(i);
        if (!best || score > best_score) {
            best = i;
            best_score = score;
        }
    }
    return best;
}

// {
//   責務: [total_visits: 子の訪問回数の合計（親の訪問回数の近似）を返す],
//   処理: [1: 各子の訪問回数を足す],
//   引数: [children: 子ノードの統計],
//   戻り値: [total: 合計],
//   副作用: [なし],
//   エラー: [なし]
// }
double total_visits(std::span<const ChildStats> children) {
    double total = 0.0;
    for (const auto& child : children)
        total += static_cast<double>(child.visits);
    return total;
}

} // namespace

double ChildStats::mean_value() const noexcept {
    if (visits == 0)
        return 0.0;
    return value_sum / static_cast<double>(visits);
}

void backup(ChildStats& child, const double value) {
    if (!std::isfinite(value))
        throw std::invalid_argument("backup value must be finite");
    child.visits += 1;
    child.value_sum += value;
}

UctStrategy::UctStrategy(const double exploration) : exploration_(exploration) {
    require_finite_nonnegative(exploration, "UCT exploration must be finite and non-negative");
}

std::string UctStrategy::name() const {
    return "uct";
}

std::optional<std::size_t> UctStrategy::select_child(std::span<const ChildStats> children) const {
    validate_children(children);
    const double parent_visits = total_visits(children);
    return best_index(children, [&](std::size_t i) {
        const auto& child = children[i];
        // 未訪問の子は必ず一度は試す。
        if (child.visits == 0)
            return std::numeric_limits<double>::infinity();
        const double bonus =
            exploration_ * std::sqrt(std::log(std::max(parent_visits, 1.0)) / static_cast<double>(child.visits));
        return child.mean_value() + bonus;
    });
}

PuctStrategy::PuctStrategy(const double exploration) : exploration_(exploration) {
    require_finite_nonnegative(exploration, "PUCT exploration must be finite and non-negative");
}

std::string PuctStrategy::name() const {
    return "puct";
}

std::optional<std::size_t> PuctStrategy::select_child(std::span<const ChildStats> children) const {
    validate_children(children);
    const double root_visits = std::sqrt(std::max(total_visits(children), 1.0));
    return best_index(children, [&](std::size_t i) {
        const auto& child = children[i];
        const double bonus = exploration_ * child.prior * root_visits / (1.0 + static_cast<double>(child.visits));
        return child.mean_value() + bonus;
    });
}

} // namespace kadoka::tree_strategy
