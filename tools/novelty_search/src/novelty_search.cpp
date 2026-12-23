#include "kadoka/novelty/novelty_search.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::novelty {
namespace {

/*
{
  "責務": {
    "validate_vector": "振る舞いの特徴ベクトルが空でなく全要素が有限かを検証する"
  },
  "処理": [
    "要素数が0なら拒否する",
    "いずれかの要素が有限値でなければ拒否する"
  ],
  "引数": {
    "vector": "検証する特徴ベクトル"
  },
  "副作用": {
    "なし": "入力を変更しない"
  },
  "エラー": {
    "invalid_argument": "空、または非有限の要素を含む"
  }
}
*/
void validate_vector(const BehaviorVector& vector) {
    // 空ベクトルは距離を定義できないため拒否する
    if (vector.empty())
        throw std::invalid_argument("behavior vector must not be empty");
    // NaN や無限大は距離を壊すため拒否する
    for (double value : vector) {
        if (!std::isfinite(value))
            throw std::invalid_argument("behavior vector elements must be finite");
    }
}

/*
{
  "責務": {
    "validate_threshold": "新規性の閾値が有限かつ0以上かを検証する"
  },
  "処理": [
    "閾値が有限かつ0以上であることを確認する"
  ],
  "引数": {
    "threshold": "検証する閾値"
  },
  "副作用": {
    "なし": "外部状態を使わない"
  },
  "エラー": {
    "invalid_argument": "負、NaN、または無限大"
  }
}
*/
void validate_threshold(double threshold) {
    // 比較を正しく行うため、有限かつ非負の閾値だけを受け付ける
    if (!std::isfinite(threshold) || threshold < 0.0)
        throw std::invalid_argument("novelty threshold must be finite and non-negative");
}

} // namespace

double behavior_distance(const BehaviorVector& lhs, const BehaviorVector& rhs) {
    validate_vector(lhs);
    validate_vector(rhs);
    // 次元が違うベクトル同士の距離は定義されないため拒否する
    if (lhs.size() != rhs.size())
        throw std::invalid_argument("behavior vectors must have the same dimension");

    double sum_of_squares = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        const double diff = lhs[i] - rhs[i];
        sum_of_squares += diff * diff;
    }
    return std::sqrt(sum_of_squares);
}

double novelty_score(const BehaviorVector& candidate, std::span<const BehaviorVector> reference,
                     std::size_t neighbor_count) {
    // 近傍が0だと平均を定義できないため拒否する
    if (neighbor_count == 0)
        throw std::invalid_argument("neighbor_count must be at least 1");
    // 参照が無いときは比べる相手が無く、スコアを定義できないため拒否する
    if (reference.empty())
        throw std::invalid_argument("reference set must not be empty");

    std::vector<double> distances;
    distances.reserve(reference.size());
    for (const BehaviorVector& other : reference)
        distances.push_back(behavior_distance(candidate, other));

    // 参照数が近傍数より少なければ、全参照を近傍とする
    const std::size_t effective = std::min(neighbor_count, distances.size());
    // 近い順に実効近傍数個だけを先頭へ寄せ、並び順に依存しない平均を得る
    std::nth_element(distances.begin(), distances.begin() + static_cast<std::ptrdiff_t>(effective - 1),
                     distances.end());

    double total = 0.0;
    for (std::size_t i = 0; i < effective; ++i)
        total += distances[i];
    return total / static_cast<double>(effective);
}

NoveltyArchive::NoveltyArchive(double threshold, std::size_t neighbor_count)
    : threshold_(threshold), neighbor_count_(neighbor_count) {
    validate_threshold(threshold_);
    // 近傍が0だと新規性スコアを計算できないため拒否する
    if (neighbor_count_ == 0)
        throw std::invalid_argument("neighbor_count must be at least 1");
}

std::optional<double> NoveltyArchive::score(const BehaviorVector& candidate) const {
    // 比べる相手が無い最初の候補は、スコアを省略して扱う
    if (entries_.empty())
        return std::nullopt;
    return novelty_score(candidate, entries_, neighbor_count_);
}

NoveltyOfferResult NoveltyArchive::offer(BehaviorVector candidate) {
    NoveltyOfferResult result;
    result.score = score(candidate);

    // アーカイブが空なら最初の振る舞いとして必ず追加する
    // スコアが閾値を厳密に超える候補だけを追加し、等しい候補は既存の振る舞いに近いとみなす
    if (!result.score.has_value() || *result.score > threshold_) {
        entries_.push_back(std::move(candidate));
        result.added = true;
    }
    return result;
}

const std::vector<BehaviorVector>& NoveltyArchive::entries() const noexcept {
    return entries_;
}

} // namespace kadoka::novelty
