#include "kadoka/median_band/median_band.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <stdexcept>

namespace kadoka::median_band {
namespace {

/* {"責務": "same_move: 2つの指し手が同じかを判定する", "処理": ["1: 移動元・移動先・打つ駒・成りを比べる"], "引数": {"a": "比較する手", "b": "比較する手"}, "戻り値": {"same": "同じ手ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

/* {"責務": "safe_pool: SAFE_MEDIANの対象を順位順のまま絞る", "処理": ["1: 詰み勝ちがあればそれだけを残す", "2: 無ければ詰み負け以外を残す", "3: 残らなければ全候補を返す"], "引数": {"candidates": "全候補", "ranking": "順位順の添字"}, "戻り値": {"pool": "帯の対象の添字（順位順）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::size_t> safe_pool(std::span<const Candidate> candidates, const std::vector<std::size_t>& ranking) {
    std::vector<std::size_t> wins;
    std::vector<std::size_t> survivors;
    for (const auto index : ranking) {
        if (candidates[index].verdict == Verdict::ForcedWin)
            wins.push_back(index);
        if (candidates[index].verdict != Verdict::ForcedLoss)
            survivors.push_back(index);
    }
    if (!wins.empty())
        return wins;
    return survivors.empty() ? ranking : survivors;
}

/* {"責務": "score_median_band: 評価値の中央値に近い順にK手を選ぶ", "処理": ["1: 中央値を求める（偶数個は中央2値の平均）", "2: 中央値との距離で安定ソートする（同距離は上位が先）", "3: K手を順位順に戻す"], "引数": {"candidates": "全候補", "pool": "対象の添字（順位順）", "width": "K（pool以下）"}, "戻り値": {"band": "帯の添字（順位順）"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::size_t> score_median_band(std::span<const Candidate> candidates, const std::vector<std::size_t>& pool,
                                           const std::size_t width) {
    const std::size_t n = pool.size();
    // 和の桁あふれを避けるため、半分にしてから足す。
    const double median = candidates[pool[(n - 1) / 2]].score / 2.0 + candidates[pool[n / 2]].score / 2.0;
    std::vector<std::size_t> positions(n);
    std::iota(positions.begin(), positions.end(), std::size_t{0});
    std::stable_sort(positions.begin(), positions.end(), [&](const std::size_t a, const std::size_t b) {
        return std::abs(candidates[pool[a]].score - median) < std::abs(candidates[pool[b]].score - median);
    });
    positions.resize(width);
    std::sort(positions.begin(), positions.end());
    std::vector<std::size_t> band;
    for (const auto position : positions)
        band.push_back(pool[position]);
    return band;
}

/* {"責務": "extract_all: 評価列ごとの帯を抽出し、手の並びの一致を確かめる", "処理": ["1: 手の並びを先頭の列と比べる", "2: 各列の帯を抽出する"], "引数": {"evaluations": "評価列", "config": "抽出の設定"}, "戻り値": {"results": "列ごとの帯。帯を作れない列があれば空の列"}, "副作用": "なし", "エラー": "手の並びが不一致ならinvalid_argument"} */
std::vector<BandResult> extract_all(std::span<const std::vector<Candidate>> evaluations, const Config& config) {
    std::vector<BandResult> results;
    for (const auto& evaluation : evaluations) {
        const bool aligned =
            std::equal(evaluation.begin(), evaluation.end(), evaluations.front().begin(), evaluations.front().end(),
                       [](const Candidate& a, const Candidate& b) { return same_move(a.move, b.move); });
        if (!aligned)
            throw std::invalid_argument("median band evaluations must list the same moves in the same order");
    }
    for (const auto& evaluation : evaluations) {
        results.push_back(extract_median_band(evaluation, config));
        if (results.back().status != Status::Selected)
            return {};
    }
    return results;
}

/* {"責務": "order_of: 2つの評価の大小関係を返す", "処理": ["1: 大きければ1、小さければ-1、等しければ0"], "引数": {"a": "評価", "b": "評価"}, "戻り値": {"order": "-1・0・1"}, "副作用": "なし", "エラー": "なし"} */
int order_of(const double a, const double b) {
    return (a > b) - (a < b);
}

} // namespace

BandResult extract_median_band(std::span<const Candidate> candidates, const Config& config) {
    if (config.width == 0)
        throw std::invalid_argument("median band width must be at least 1");
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        for (std::size_t j = i + 1; j < candidates.size(); ++j) {
            if (same_move(candidates[i].move, candidates[j].move))
                throw std::invalid_argument("median band candidates must not repeat a move");
        }
    }

    BandResult result;
    if (candidates.empty())
        return result;
    // 一部だけで順位を付けると中央がずれるため、全候補の評価が揃わなければ帯を作らない。
    for (const auto& candidate : candidates) {
        if (!candidate.complete || !std::isfinite(candidate.score)) {
            result.status = Status::IncompleteEvaluation;
            return result;
        }
    }
    for (const auto& candidate : candidates) {
        if (candidate.nominal_depth != candidates.front().nominal_depth) {
            result.status = Status::UnequalDepth;
            return result;
        }
    }

    result.ranking.resize(candidates.size());
    std::iota(result.ranking.begin(), result.ranking.end(), std::size_t{0});
    std::stable_sort(result.ranking.begin(), result.ranking.end(), [&](const std::size_t a, const std::size_t b) {
        return candidates[a].score > candidates[b].score;
    });

    const auto pool = config.safe ? safe_pool(candidates, result.ranking) : result.ranking;
    const std::size_t width = std::min(config.width, pool.size());
    result.saturated = pool.size() <= config.width;
    if (config.center == BandCenter::RankMedian) {
        // 切り捨てにより、同じ距離の順位が2つある時は上位側を帯に入れる。
        const std::size_t start = (pool.size() - width) / 2;
        result.band.assign(pool.begin() + static_cast<std::ptrdiff_t>(start),
                           pool.begin() + static_cast<std::ptrdiff_t>(start + width));
    } else {
        result.band = score_median_band(candidates, pool, width);
    }
    result.status = Status::Selected;
    return result;
}

BandResult select_median_band(std::span<const Candidate> candidates, const Config& config, const RandomSource& random) {
    if (!random)
        throw std::invalid_argument("median band requires a random source");
    BandResult result = extract_median_band(candidates, config);
    if (result.status != Status::Selected)
        return result;

    // 剰余の偏りを除くため、端数の範囲の値は捨てて引き直す。標準の分布は処理系で結果が変わるため使わない。
    const std::uint64_t size = result.band.size();
    const std::uint64_t threshold = (std::uint64_t{0} - size) % size;
    std::uint64_t draw = random();
    for (int attempt = 1; draw < threshold; ++attempt) {
        if (attempt >= 64)
            throw std::runtime_error("median band random source keeps returning rejected values");
        draw = random();
    }
    const std::size_t selected = result.band[static_cast<std::size_t>(draw % size)];
    result.selected = selected;

    // 後悔と最悪との差は、絞り込みの前の全候補を基準にする。
    result.median_regret = candidates[result.ranking.front()].score - candidates[selected].score;
    result.worst_gap = candidates[selected].score - candidates[result.ranking.back()].score;
    // 帯は順位順なので、先頭が最大で末尾が最小になる。
    result.band_spread = candidates[result.band.front()].score - candidates[result.band.back()].score;
    return result;
}

BandResult select_median_band(std::span<const Candidate> candidates, const Config& config, const std::uint64_t seed) {
    std::mt19937_64 engine(seed);
    return select_median_band(candidates, config, RandomSource([&engine] { return engine(); }));
}

std::optional<double> band_membership_stability(std::span<const std::vector<Candidate>> evaluations,
                                                const Config& config) {
    if (evaluations.size() < 2)
        return std::nullopt;
    const auto results = extract_all(evaluations, config);
    if (results.empty() || results.front().band.empty())
        return std::nullopt;

    double total = 0.0;
    for (std::size_t i = 1; i < results.size(); ++i) {
        const auto& previous = results[i - 1].band;
        const auto& current = results[i].band;
        std::size_t common = 0;
        for (const auto index : current)
            common += static_cast<std::size_t>(std::count(previous.begin(), previous.end(), index));
        total += static_cast<double>(common) / static_cast<double>(previous.size() + current.size() - common);
    }
    return total / static_cast<double>(results.size() - 1);
}

std::optional<double> median_confidence(std::span<const std::vector<Candidate>> evaluations, const Config& config) {
    if (evaluations.size() < 2)
        return std::nullopt;
    const auto results = extract_all(evaluations, config);
    if (results.empty() || evaluations.front().size() < 2)
        return std::nullopt;

    std::size_t kept = 0;
    std::size_t total = 0;
    for (std::size_t step = 1; step < evaluations.size(); ++step) {
        const auto& previous = evaluations[step - 1];
        const auto& current = evaluations[step];
        for (const auto member : results.back().band) {
            for (std::size_t other = 0; other < current.size(); ++other) {
                if (other == member)
                    continue;
                ++total;
                if (order_of(previous[member].score, previous[other].score) ==
                    order_of(current[member].score, current[other].score))
                    ++kept;
            }
        }
    }
    return static_cast<double>(kept) / static_cast<double>(total);
}

} // namespace kadoka::median_band
