#include "kadoka/move_selector/move_selector.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::move_selector {
namespace {

// {
//   責務: [valid_candidates: 有限のスコアを持つ候補だけを、元の順序を保って取り出す],
//   処理: [1: 非有限のスコアを除外する] [2: 残りを元の順序で並べる],
//   引数: [candidates: スコア付きの候補手],
//   戻り値: [valid: 有効な候補の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<ScoredMove> valid_candidates(std::span<const ScoredMove> candidates) {
    std::vector<ScoredMove> valid;
    valid.reserve(candidates.size());
    for (const auto& candidate : candidates) {
        // NaNと無限大は比較が成り立たないため、候補から外す。
        if (std::isfinite(candidate.score))
            valid.push_back(candidate);
    }
    return valid;
}

// {
//   責務: [sort_descending: 有効な候補をスコア降順に並べる（同点は元の順序を保つ）],
//   処理: [1: 安定ソートでスコア降順にする],
//   引数: [candidates: 並べ替える候補の列]（参照で直接並べ替える）,
//   戻り値: [],
//   副作用: [candidatesの順序が変わる],
//   エラー: [なし]
// }
void sort_descending(std::vector<ScoredMove>& candidates) {
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const ScoredMove& lhs, const ScoredMove& rhs) { return lhs.score > rhs.score; });
}

} // namespace

std::string ArgmaxSelector::name() const {
    return "argmax";
}

std::optional<Move> ArgmaxSelector::select(std::span<const ScoredMove> candidates) {
    // 最高点を更新するときだけ採用するので、同点は先に並んだ手が残る。
    std::optional<ScoredMove> best;
    for (const auto& candidate : candidates) {
        if (!std::isfinite(candidate.score))
            continue;
        if (!best || candidate.score > best->score)
            best = candidate;
    }
    if (!best)
        return std::nullopt;
    return best->move;
}

TopKSelector::TopKSelector(const std::size_t k, const std::uint64_t seed) : k_(k), rng_(seed) {
    if (k == 0)
        throw std::invalid_argument("TopKSelector requires k >= 1");
}

std::string TopKSelector::name() const {
    return "top_k";
}

std::optional<Move> TopKSelector::select(std::span<const ScoredMove> candidates) {
    auto valid = valid_candidates(candidates);
    if (valid.empty())
        return std::nullopt;
    sort_descending(valid);

    // 候補がk未満なら全部を抽選の対象にする。
    const std::size_t pool_size = std::min(k_, valid.size());
    // std::uniform_int_distribution は実装ごとに結果が変わるため使わず、
    // 64bit乱数の剰余で引く。k が小さい場合の偏りは無視できる程度で、結果は処理系に依存しない。
    const auto draw = static_cast<std::size_t>(rng_() % pool_size);
    return valid[draw].move;
}

NearBestRandomizer::NearBestRandomizer(const double threshold, const double rate, const std::uint64_t seed,
                                       const NearBestWeighting weighting)
    : threshold_(threshold), rate_(rate), weighting_(weighting), rng_(seed) {
    if (!std::isfinite(threshold) || threshold < 0.0)
        throw std::invalid_argument("NearBestRandomizer threshold must be finite and non-negative");
    if (!std::isfinite(rate) || rate < 0.0 || rate > 1.0)
        throw std::invalid_argument("NearBestRandomizer rate must be finite and within [0, 1]");
}

std::string NearBestRandomizer::name() const {
    // 重みの方式ごとに表示名を変え、ログと設定から区別できるようにする。
    if (weighting_ == NearBestWeighting::linear_gap)
        return "near_best_randomizer_linear_gap";
    return "near_best_randomizer";
}

std::optional<Move> NearBestRandomizer::select(std::span<const ScoredMove> candidates) {
    const auto valid = valid_candidates(candidates);
    if (valid.empty())
        return std::nullopt;

    double best_score = valid.front().score;
    for (const auto& candidate : valid)
        best_score = std::max(best_score, candidate.score);

    // 閾値内の候補を元の順のまま集める。
    std::vector<ScoredMove> near;
    for (const auto& candidate : valid) {
        if (candidate.score >= best_score - threshold_)
            near.push_back(candidate);
    }
    // 近似候補が1手だけなら明確差なので、乱数を使わず唯一の手を返す（明確差では不発）。
    if (near.size() == 1)
        return near.front().move;
    // 最高点の手（同点なら先の手）。
    const auto best_move = std::find_if(valid.begin(), valid.end(), [best_score](const ScoredMove& c) {
                               return c.score == best_score;
                           })->move;
    // 散らす確率が0なら乱数を消費せず最高点を返す（zero mode）。
    if (rate_ == 0.0)
        return best_move;

    // 確率の判定と抽選は、標準ライブラリの分布を使わず64bit乱数から直接作る（処理系に依存しないため）。
    const double roll = static_cast<double>(rng_() >> 11) * 0x1.0p-53;
    if (roll >= rate_)
        return best_move;

    if (weighting_ == NearBestWeighting::uniform)
        return near[static_cast<std::size_t>(rng_() % near.size())].move;

    // linear_gap: 重みは threshold - (最高点との差) で、最高点が threshold、閾値の境目が 0 になる。
    // 閾値が 0 のときは重みの合計が 0 になるため、全候補を重み 1 とする（一様と同じ）。
    std::vector<double> weights;
    weights.reserve(near.size());
    double total = 0.0;
    for (const auto& candidate : near) {
        const double weight = threshold_ > 0.0 ? std::max(0.0, threshold_ - (best_score - candidate.score)) : 1.0;
        weights.push_back(weight);
        total += weight;
    }
    // 0以上 total 未満の一様な実数で、重みの区間を引く（末尾は丸め誤差の吸収先）。
    const double pick = static_cast<double>(rng_() >> 11) * 0x1.0p-53 * total;
    double accumulated = 0.0;
    for (std::size_t i = 0; i < near.size(); ++i) {
        accumulated += weights[i];
        if (pick < accumulated)
            return near[i].move;
    }
    return near.back().move;
}

FallbackSelector::FallbackSelector(std::unique_ptr<MoveSelector> primary, std::unique_ptr<MoveSelector> fallback)
    : primary_(std::move(primary)), fallback_(std::move(fallback)) {
    if (!primary_ || !fallback_)
        throw std::invalid_argument("FallbackSelector requires both primary and fallback selectors");
}

std::string FallbackSelector::name() const {
    return primary_->name() + "+fallback(" + fallback_->name() + ")";
}

std::optional<Move> FallbackSelector::select(std::span<const ScoredMove> candidates) {
    if (auto move = primary_->select(candidates))
        return move;
    return fallback_->select(candidates);
}

} // namespace kadoka::move_selector
