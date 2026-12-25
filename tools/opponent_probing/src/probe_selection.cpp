#include "kadoka/opponent_probing/probe_selection.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::opponent_probing {
namespace {

/*
{
  "責務": { "is_unit_value": "値が [0,1] の有限値かを判定する" },
  "処理": ["NaN と無限大は偽にする", "0 以上 1 以下の範囲に入るかを肯定の形で比べる"],
  "引数": { "value": "判定する値" },
  "戻り値": { "unit": "[0,1] の有限値なら true" },
  "副作用": { "状態": "なし" },
  "エラー": {},
  "補足": ["NaN との比較は偽になるため、範囲外の否定ではなく範囲内の肯定で書く"]
}
*/
bool is_unit_value(double value) {
    // 有限かつ範囲内の値だけを真とする（NaN は比較で偽になる）
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

void validate_weight(double weight) {
    // 探り手の重みは [0,1] の有限値に限る
    if (!is_unit_value(weight)) {
        throw std::invalid_argument("weight must be a finite value in [0, 1]");
    }
}

void validate_candidates(std::span<const ProbeCandidate> candidates) {
    // 候補が無いと選べないため空は拒否する
    if (candidates.empty()) {
        throw std::invalid_argument("candidates must not be empty");
    }
    for (const ProbeCandidate& candidate : candidates) {
        if (!is_unit_value(candidate.strength)) {
            throw std::invalid_argument("strength must be a finite value in [0, 1]");
        }
        if (!is_unit_value(candidate.information)) {
            throw std::invalid_argument("information must be a finite value in [0, 1]");
        }
    }
}

double blended_score(const ProbeCandidate& candidate, double weight) {
    validate_weight(weight);
    // 強さと情報価値を重みで按分する（重み 0 と 1 では片方だけになる）
    return (1.0 - weight) * candidate.strength + weight * candidate.information;
}

SelectionResult select_weighted(std::span<const ProbeCandidate> candidates, double weight) {
    validate_weight(weight);
    validate_candidates(candidates);

    // 先頭の候補を最良の初期値として始める
    SelectionResult best{0, blended_score(candidates[0], weight)};
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const double score = blended_score(candidates[i], weight);
        // 混合スコアが大きい候補、または同点で強さが大きい候補に置き換える。同点かつ同強さなら先のままにする
        const bool better_score = score > best.score;
        const bool tie_with_stronger = score == best.score && candidates[i].strength > candidates[best.index].strength;
        if (better_score || tie_with_stronger) {
            best = SelectionResult{i, score};
        }
    }
    return best;
}

void validate_budget(const ProbeBudget& budget) {
    // 強さの低下幅は [0,1] の有限値に限る（max_probes は任意の値を許す）
    if (!is_unit_value(budget.max_strength_loss)) {
        throw std::invalid_argument("max_strength_loss must be a finite value in [0, 1]");
    }
}

SelectionResult select_within_budget(std::span<const ProbeCandidate> candidates, double weight,
                                     const ProbeBudget& budget, std::size_t probes_used) {
    validate_budget(budget);
    validate_weight(weight);
    validate_candidates(candidates);

    // 最強の候補（強さが最大。同点なら添字の小さい候補）を求める
    std::size_t strongest = 0;
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        if (candidates[i].strength > candidates[strongest].strength) {
            strongest = i;
        }
    }
    const SelectionResult strongest_result{strongest, blended_score(candidates[strongest], weight)};

    // 探りの回数の上限に達していれば、探らずに最強の候補を返す
    if (probes_used >= budget.max_probes) {
        return strongest_result;
    }

    const SelectionResult chosen = select_weighted(candidates, weight);
    // 選んだ候補の強さが最良から許容幅を超えて下がるなら、最強の候補に戻す（境界は許す）
    const double floor = candidates[strongest].strength - budget.max_strength_loss;
    if (candidates[chosen.index].strength < floor) {
        return strongest_result;
    }
    return chosen;
}

ProbeBudget default_probe_budget() {
    // 既定値の定数から予算を組み立てる（仮の値 #286）
    return ProbeBudget{default_max_probes, default_max_strength_loss};
}

std::vector<std::size_t> pareto_front(std::span<const ProbeCandidate> candidates) {
    validate_candidates(candidates);

    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        bool dominated = false;
        for (std::size_t j = 0; j < candidates.size() && !dominated; ++j) {
            if (j == i) {
                continue;
            }
            // j が両方で以上、かつどちらかで厳密に大きければ、i は優越されている
            const bool both_geq = candidates[j].strength >= candidates[i].strength &&
                                  candidates[j].information >= candidates[i].information;
            const bool one_gt = candidates[j].strength > candidates[i].strength ||
                                candidates[j].information > candidates[i].information;
            dominated = both_geq && one_gt;
        }
        if (!dominated) {
            indices.push_back(i);
        }
    }
    return indices;
}

} // namespace kadoka::opponent_probing
