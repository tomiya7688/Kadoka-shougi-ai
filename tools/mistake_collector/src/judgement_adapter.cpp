#include "kadoka/mining/judgement_adapter.hpp"

#include <stdexcept>

namespace kadoka::mining {

std::vector<JudgementCase> make_judgement_cases(const std::span<const JudgedMoveSample> samples,
                                                const VerdictThresholds& thresholds) {
    // NaN は比較がすべて偽になるため、範囲の肯定条件を否定して拒否する
    if (!(thresholds.unsafe_badness >= 0.0 && thresholds.unsafe_badness <= 1.0))
        throw std::invalid_argument("unsafe_badness must be finite and within [0, 1]");

    // 空の入力でも閾値の不正を拒否する
    (void)shogi::training::validate_thresholds(thresholds.observed);

    std::vector<JudgementCase> cases;
    cases.reserve(samples.size());
    for (const auto& sample : samples) {
        if (!(sample.predicted.badness >= 0.0 && sample.predicted.badness <= 1.0))
            throw std::invalid_argument("badness must be finite and within [0, 1]");
        // 観測値と信頼度の検査も、悪手ラベル生成器の規則に従う
        const bool labeled = !shogi::training::generate_bad_move_labels({sample.observed}, thresholds.observed).empty();
        cases.push_back(JudgementCase{
            sample.provenance,
            sample.predicted.badness < thresholds.unsafe_badness ? SafetyVerdict::safe : SafetyVerdict::unsafe,
            labeled ? SafetyVerdict::unsafe : SafetyVerdict::safe, sample.observed.confidence});
    }
    return cases;
}

} // namespace kadoka::mining
