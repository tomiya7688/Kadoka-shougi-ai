#include "kadoka/move_ordering/move_ordering.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::move_ordering {
namespace {

/* {
  "責務": "same_move: 2つの指し手が同一かを、始点・終点・駒種・成りで比べる",
  "処理": "1: 始点の有無と値を比べる 2: 終点・打つ駒種・成りを比べる",
  "引数": "lhs: 比べる指し手 rhs: 比べる指し手",
  "戻り値": "同一ならtrue",
  "副作用": "なし",
  "エラー": "なし"
} */
bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

} // namespace

std::vector<ScoredMove> order_by_score(std::span<const ScoredMove> candidates) {
    std::vector<ScoredMove> ordered;
    ordered.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        // NaNと無限大は比較が成り立たないため、並べ替えの対象から外す。
        if (std::isfinite(candidate.score))
            ordered.push_back(candidate);
    }
    // 安定ソートなので、同点の候補は生成された元の順を保つ。
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const ScoredMove& lhs, const ScoredMove& rhs) { return lhs.score > rhs.score; });
    return ordered;
}

bool top_k_hit(const OrderingSample& sample, const std::size_t k) {
    if (k == 0)
        throw std::invalid_argument("top_k_hit requires k >= 1");

    const auto ordered = order_by_score(sample.candidates);
    // 候補がk件未満なら、全件を上位とみなす。
    const std::size_t limit = std::min(k, ordered.size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (same_move(ordered[i].move, sample.best))
            return true;
    }
    return false;
}

std::optional<double> top_k_hit_rate(std::span<const OrderingSample> samples, const std::size_t k) {
    if (k == 0)
        throw std::invalid_argument("top_k_hit_rate requires k >= 1");
    if (samples.empty())
        return std::nullopt;

    std::size_t hits = 0;
    for (const auto& sample : samples) {
        if (top_k_hit(sample, k))
            ++hits;
    }
    return static_cast<double>(hits) / static_cast<double>(samples.size());
}

} // namespace kadoka::move_ordering
