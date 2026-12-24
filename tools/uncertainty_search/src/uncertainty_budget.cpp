#include "kadoka/uncertainty_search/uncertainty_budget.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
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

/*
{
  "責務": "評価値と半幅が racing の判定に使えるかを検証する",
  "処理": ["件数が一致し 1 以上かを調べる", "評価値が有限かを調べる", "半幅が有限かつ非負かを調べる"],
  "引数": { "scores": "候補手ごとの評価値", "radii": "候補手ごとの区間の半幅" },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "件数の不一致、空、評価値の非有限、半幅の非有限または負は std::invalid_argument"
}
*/
void require_scores_and_radii(const std::vector<double>& scores, const std::vector<double>& radii) {
    if (scores.empty())
        throw std::invalid_argument("scores must not be empty");
    if (scores.size() != radii.size())
        throw std::invalid_argument("scores and radii must have the same size");
    for (const double score : scores) {
        if (!std::isfinite(score))
            throw std::invalid_argument("score must be finite");
    }
    for (const double radius : radii) {
        if (!std::isfinite(radius) || radius < 0.0)
            throw std::invalid_argument("radius must be finite and nonnegative");
    }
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
  "責務": "候補手の評価値の区間が首位と重なり、順位が不確かな候補だけを判定する",
  "処理": [
    "評価値と半幅を検証し、評価値が最大の候補（同値は先頭）を首位とする",
    "首位の区間の下端を 首位の評価値 − 首位の半幅 として求める",
    "首位以外は 評価値 + 半幅 が下端以上なら不確かとする",
    "首位は、首位以外の 評価値 + 半幅 のいずれかが下端以上なら不確かとする"
  ],
  "引数": { "scores": "候補手ごとの評価値", "radii": "候補手ごとの区間の半幅" },
  "戻り値": "候補手ごとの不確かさの判定（入力と同じ順序）",
  "副作用": "なし",
  "エラー": "件数の不一致、空、評価値の非有限、半幅の非有限または負は std::invalid_argument"
}
*/
std::vector<bool> select_ambiguous_candidates(const std::vector<double>& scores, const std::vector<double>& radii) {
    require_scores_and_radii(scores, radii);
    const std::size_t count = scores.size();
    std::size_t best = 0;
    for (std::size_t i = 1; i < count; ++i) {
        if (scores[i] > scores[best])
            best = i;
    }

    std::vector<bool> ambiguous(count, false);
    if (count == 1)
        return ambiguous;

    // 首位の区間の下端。他候補の上端がこれ以上なら順位が重なる
    const double leader_lower = scores[best] - radii[best];
    bool any_rival_overlaps = false;
    for (std::size_t i = 0; i < count; ++i) {
        if (i == best)
            continue;
        const bool overlaps = scores[i] + radii[i] >= leader_lower;
        ambiguous[i] = overlaps;
        any_rival_overlaps = any_rival_overlaps || overlaps;
    }
    ambiguous[best] = any_rival_overlaps;
    return ambiguous;
}

/*
{
  "責務": "順位が不確かな候補だけへ、半幅に比例して探索量を配分する",
  "処理": [
    "select_ambiguous_candidates で不確かな候補を判定する",
    "不確かな候補の半幅だけを集め、allocate_by_uncertainty で合計予算を配分する",
    "配分を元の候補の位置へ戻し、不確かでない候補は 0 のままにする"
  ],
  "引数": {
    "scores": "候補手ごとの評価値",
    "radii": "候補手ごとの区間の半幅",
    "total_units": "全候補の合計予算"
  },
  "戻り値": "候補手ごとの配分量（入力と同じ順序）",
  "副作用": "なし",
  "エラー": "select_ambiguous_candidates と同じ条件で std::invalid_argument"
}
*/
std::vector<std::uint64_t> allocate_racing_budget(const std::vector<double>& scores, const std::vector<double>& radii,
                                                  const std::uint64_t total_units) {
    const std::vector<bool> ambiguous = select_ambiguous_candidates(scores, radii);
    std::vector<std::uint64_t> units(scores.size(), 0);

    std::vector<std::size_t> positions;
    std::vector<double> ambiguous_radii;
    for (std::size_t i = 0; i < scores.size(); ++i) {
        if (ambiguous[i]) {
            positions.push_back(i);
            ambiguous_radii.push_back(radii[i]);
        }
    }
    if (positions.empty())
        return units;

    const std::vector<std::uint64_t> shares = allocate_by_uncertainty(ambiguous_radii, total_units);
    for (std::size_t k = 0; k < positions.size(); ++k)
        units[positions[k]] = shares[k];
    return units;
}

/*
{
  "責務": "racing の追加探索を続けるかを、不確かな候補の有無と打ち切り回数の上限から判定する（探索は行わない）",
  "処理": [
    "max_rounds が 1 以上であることを検証する",
    "ambiguous が 1 件以上であることを検証する",
    "不確かな候補が無ければ false を返す",
    "rounds_done が max_rounds 未満なら true、以上なら false を返す"
  ],
  "引数": {
    "ambiguous": "select_ambiguous_candidates の判定結果",
    "rounds_done": "これまでに完了した racing の回数",
    "max_rounds": "打ち切り回数の上限（1 以上）"
  },
  "戻り値": "追加の探索を続けるなら true、停止するなら false",
  "副作用": "なし",
  "エラー": "max_rounds が 0、ambiguous が空の場合は std::invalid_argument"
}
*/
bool should_continue_racing(const std::vector<bool>& ambiguous, const std::uint32_t rounds_done,
                            const std::uint32_t max_rounds) {
    if (max_rounds == 0)
        throw std::invalid_argument("max_rounds must be at least 1");
    if (ambiguous.empty())
        throw std::invalid_argument("ambiguous must not be empty");

    const bool any_ambiguous = std::any_of(ambiguous.begin(), ambiguous.end(), [](const bool b) { return b; });
    return any_ambiguous && rounds_done < max_rounds;
}

} // namespace kadoka::uncertainty_search
