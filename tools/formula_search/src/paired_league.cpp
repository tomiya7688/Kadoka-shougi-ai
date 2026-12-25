#include "kadoka/formula_search/paired_league.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>

namespace kadoka::formula_search {

/* {
  "責務": "paired対局の得点列を集計し、正規近似の信頼区間を求める",
  "処理": [
    "各組の得点が有限で 0.0〜kMaxPairScore の範囲にあるか検証する",
    "組数が2未満なら nullopt を返す",
    "1組あたりの得点（合計 / 2）の平均と不偏標本分散から標準誤差を求め、z で信頼区間を作る"
  ],
  "引数": {
    "pair_scores": "各組の候補側の得点合計",
    "z": "信頼区間の臨界値"
  },
  "戻り値": "集計結果。組数が2未満なら nullopt",
  "副作用": {},
  "エラー": {"std::invalid_argument": "得点が範囲外・非有限、または z が正の有限値でないとき"}
} */
std::optional<PairedSummary> summarize_paired(const std::span<const double> pair_scores, const double z) {
    if (!std::isfinite(z) || z <= 0.0)
        throw std::invalid_argument("z は正の有限値である必要があります");
    for (const double score : pair_scores) {
        if (!std::isfinite(score) || score < 0.0 || score > kMaxPairScore)
            throw std::invalid_argument("組の得点は 0.0〜2.0 の有限値である必要があります");
    }
    if (pair_scores.size() < 2)
        return std::nullopt;

    // 1組あたりの得点（0.0〜1.0）に直してから統計量を求める。
    const double count = static_cast<double>(pair_scores.size());
    double sum = 0.0;
    for (const double score : pair_scores)
        sum += score / 2.0;
    const double mean = sum / count;

    double squared = 0.0;
    for (const double score : pair_scores) {
        const double diff = score / 2.0 - mean;
        squared += diff * diff;
    }
    const double variance = squared / (count - 1.0);
    const double standard_error = std::sqrt(variance / count);

    PairedSummary summary;
    summary.pairs = pair_scores.size();
    summary.mean = mean;
    summary.standard_error = standard_error;
    summary.ci_low = mean - z * standard_error;
    summary.ci_high = mean + z * standard_error;
    return summary;
}

/* {
  "責務": "三分割が条件を満たすか検証する",
  "処理": [
    "三つの集合がすべて空でないことを確かめる",
    "各集合の中に重複がないことを確かめる",
    "三つの集合どうしが互いに素であることを確かめる"
  ],
  "引数": {"split": "検証する三分割"},
  "戻り値": "条件を満たせば true",
  "副作用": {},
  "エラー": {}
} */
bool is_valid_holdout_split(const HoldoutSplit& split) {
    const std::vector<const std::vector<std::string>*> groups{&split.generation, &split.selection, &split.holdout};
    std::unordered_set<std::string> seen;
    for (const auto* group : groups) {
        if (group->empty())
            return false;
        std::unordered_set<std::string> inside;
        for (const std::string& id : *group) {
            if (!inside.insert(id).second)
                return false;
            if (!seen.insert(id).second)
                return false;
        }
    }
    return true;
}

/* {
  "責務": "最終評価に使えるholdoutのIDを、選抜に使ったIDを除いて返す",
  "処理": ["holdout の各IDのうち、used_for_selection に含まれないものを元の順序で返す"],
  "引数": {
    "holdout": "最終評価専用のID",
    "used_for_selection": "選抜・生成で使用済みのID"
  },
  "戻り値": "最終評価に使ってよいID（元の順序を保つ）",
  "副作用": {},
  "エラー": {}
} */
std::vector<std::string> final_evaluation_ids(const std::span<const std::string> holdout,
                                              const std::span<const std::string> used_for_selection) {
    const std::unordered_set<std::string> used(used_for_selection.begin(), used_for_selection.end());
    std::vector<std::string> result;
    result.reserve(holdout.size());
    for (const std::string& id : holdout) {
        if (used.find(id) == used.end())
            result.push_back(id);
    }
    return result;
}

} // namespace kadoka::formula_search
