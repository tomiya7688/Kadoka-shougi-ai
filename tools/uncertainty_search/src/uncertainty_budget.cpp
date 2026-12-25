#include "kadoka/uncertainty_search/uncertainty_budget.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace {

/*
{
  "責務": "不確かさの入力が探索量配分に使えるかを検証する",
  "処理": ["件数が 1 以上かを調べる", "各値が有限かつ非負かを調べる", "合計が有限かを調べる"],
  "引数": { "uncertainties": "候補手ごとの不確かさ" },
  "戻り値": "不確かさの合計",
  "副作用": "なし",
  "エラー": "空、非有限、負、合計の非有限は std::invalid_argument"
}
*/
double require_uncertainties(const std::vector<double>& uncertainties) {
    if (uncertainties.empty())
        throw std::invalid_argument("uncertainties must not be empty");
    double sum = 0.0;
    for (const double value : uncertainties) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("uncertainty must be finite and nonnegative");
        sum += value;
    }
    if (!std::isfinite(sum))
        throw std::invalid_argument("sum of uncertainties must be finite");
    return sum;
}

} // namespace

namespace kadoka::uncertainty_search {

/*
{
  "責務": "候補手ごとの不確かさに比例して、合計予算以下の探索量を整数で配分する",
  "処理": [
    "不確かさを検証し、合計が 0 なら全候補へ 0 を返す",
    "各候補の比率 不確かさ ÷ 合計 に予算を掛けて床関数で整数化する",
    "残りの予算を超えないよう各候補の配分を残量で抑え、残量を減らす"
  ],
  "引数": { "uncertainties": "候補手ごとの不確かさ", "total_units": "合計予算" },
  "戻り値": "候補手ごとの配分量（入力順）",
  "副作用": "なし",
  "エラー": "不確かさが空、非有限、または負の場合は std::invalid_argument"
}
*/
std::vector<std::uint64_t> allocate_by_uncertainty(const std::vector<double>& uncertainties,
                                                   const std::uint64_t total_units) {
    const double sum = require_uncertainties(uncertainties);
    std::vector<std::uint64_t> units(uncertainties.size(), 0);
    if (sum <= 0.0)
        return units;

    // 整数化の誤差で合計が予算を超えないよう、残量を最後まで持ち回す
    std::uint64_t remaining = total_units;
    for (std::size_t i = 0; i < uncertainties.size(); ++i) {
        const double share = uncertainties[i] / sum;
        const double exact = std::floor(share * static_cast<double>(total_units));
        // 負にならない床値へ直し、残量を超えた分は残量へ丸める
        const auto floored = exact <= 0.0 ? std::uint64_t{0} : static_cast<std::uint64_t>(exact);
        units[i] = std::min(floored, remaining);
        remaining -= units[i];
    }
    return units;
}

/*
{
  "責務": "提案された配分が非負で有限かつ合計予算以下かを検査する",
  "処理": [
    "予算が有限かつ非負かを調べる",
    "各配分量を有限かつ非負として検査する",
    "合計を求め、有限かつ予算以下かを検査する"
  ],
  "引数": { "allocation": "提案配分量", "total_units": "合計予算" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "非有限、負、合計が予算超過または非有限なら std::invalid_argument"
}
*/
void validate_allocation(const std::vector<double>& allocation, const double total_units) {
    if (!std::isfinite(total_units) || total_units < 0.0)
        throw std::invalid_argument("total_units must be finite and nonnegative");
    double sum = 0.0;
    for (const double value : allocation) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("allocation must be finite and nonnegative");
        sum += value;
    }
    if (!std::isfinite(sum))
        throw std::invalid_argument("sum of allocation must be finite");
    if (sum > total_units)
        throw std::invalid_argument("allocation exceeds total_units");
}

/*
{
  "責務": "候補手の信頼区間から、最良候補に追い越される可能性が残る候補を選ぶ（racing の淘汰規則）",
  "処理": [
    "平均と半幅の件数が一致し 1 以上かを検査し、各値が有限かつ半幅が非負かを検査する",
    "各候補の下限と上限を計算し、非有限になれば拒否する",
    "最良候補の下限（下限の最大値）以上の上限を持つ候補を対象とする"
  ],
  "引数": { "means": "候補手ごとの平均", "radii": "候補手ごとの信頼区間の半幅" },
  "戻り値": "候補手ごとの対象フラグ（入力順）",
  "副作用": "なし",
  "エラー": "空、件数不一致、非有限、半幅の負、下限や上限の非有限は std::invalid_argument"
}
*/
std::vector<bool> contested_candidates(const std::vector<double>& means, const std::vector<double>& radii) {
    if (means.empty())
        throw std::invalid_argument("means must not be empty");
    if (means.size() != radii.size())
        throw std::invalid_argument("means and radii must have the same size");

    // 最良候補の下限（全候補の下限の最大値）を求める
    double best_lower = -std::numeric_limits<double>::infinity();
    std::vector<double> uppers(means.size(), 0.0);
    for (std::size_t i = 0; i < means.size(); ++i) {
        if (!std::isfinite(means[i]))
            throw std::invalid_argument("mean must be finite");
        if (!std::isfinite(radii[i]) || radii[i] < 0.0)
            throw std::invalid_argument("radius must be finite and nonnegative");
        const double lower = means[i] - radii[i];
        const double upper = means[i] + radii[i];
        if (!std::isfinite(lower) || !std::isfinite(upper))
            throw std::invalid_argument("bound must be finite");
        best_lower = std::max(best_lower, lower);
        uppers[i] = upper;
    }

    // 上限が最良の下限に届かない候補は最良になりえないので対象から外す
    std::vector<bool> contested(means.size(), false);
    for (std::size_t i = 0; i < means.size(); ++i)
        contested[i] = uppers[i] >= best_lower;
    return contested;
}

} // namespace kadoka::uncertainty_search
