#include "kadoka/game_discovery/rule_hypothesis.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::game_discovery {

std::size_t RuleHypothesisSet::add(std::string name, RuleBeliefConfig config) {
    // 名前は空でなく、既存の規則候補と重複してはならない。
    if (name.empty())
        throw std::invalid_argument("規則規則候補の名前は空にできません");
    const bool duplicated =
        std::any_of(entries_.begin(), entries_.end(), [&name](const Entry& entry) { return entry.name == name; });
    if (duplicated)
        throw std::invalid_argument("規則規則候補の名前が重複しています");
    // 信念の設定は RuleBelief の構築時に検査される。
    entries_.push_back(Entry{std::move(name), RuleBelief(config)});
    return entries_.size() - 1;
}

std::vector<bool> RuleHypothesisSet::observe(bool actual_legal, const std::vector<bool>& predictions,
                                             EvaluationPhase phase) {
    // 途中で失敗して一部だけ更新されないよう、すべての検査を変更の前に行う。
    if (!allows_belief_update(phase))
        throw std::logic_error("Frozen段階では規則規則候補の信念を更新できません");
    if (predictions.size() != entries_.size())
        throw std::invalid_argument("予測の件数が規則規則候補の件数と一致しません");

    std::vector<bool> contradicted;
    contradicted.reserve(entries_.size());
    for (std::size_t i = 0; i < entries_.size(); ++i)
        contradicted.push_back(entries_[i].belief.observe(actual_legal, predictions[i], phase));
    return contradicted;
}

std::optional<std::size_t> RuleHypothesisSet::leading() const {
    if (entries_.empty())
        return std::nullopt;
    // 食い違いが少ない順、同点なら観測が多い順、さらに同点なら登録順で比べる。
    std::size_t best = 0;
    for (std::size_t i = 1; i < entries_.size(); ++i) {
        const RuleBelief& candidate = entries_[i].belief;
        const RuleBelief& current = entries_[best].belief;
        if (candidate.contradiction_count() < current.contradiction_count() ||
            (candidate.contradiction_count() == current.contradiction_count() &&
             candidate.evidence_count() > current.evidence_count()))
            best = i;
    }
    return best;
}

const RuleBelief& RuleHypothesisSet::belief(std::size_t index) const {
    if (index >= entries_.size())
        throw std::out_of_range("規則規則候補の添字が範囲外です");
    return entries_[index].belief;
}

std::string_view RuleHypothesisSet::name(std::size_t index) const {
    if (index >= entries_.size())
        throw std::out_of_range("規則規則候補の添字が範囲外です");
    return entries_[index].name;
}

std::size_t RuleHypothesisSet::size() const noexcept {
    return entries_.size();
}

} // namespace kadoka::game_discovery
