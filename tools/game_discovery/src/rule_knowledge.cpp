#include "kadoka/game_discovery/rule_knowledge.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::game_discovery {

namespace {

/* {
  "責務": {"level_index": "知識段階を0から5の番号へ変換する"},
  "処理": ["列挙値を整数へ変換する"],
  "引数": {"level": "知識段階"},
  "戻り値": {"index": "R0は0、R5は5"}
} */
int level_index(RuleKnowledgeLevel level) noexcept {
    return static_cast<int>(level);
}

} // namespace

HiddenRuleItems hidden_rule_items(RuleKnowledgeLevel level) noexcept {
    // 段階は累積。番号が大きいほど多くの項目を隠す。
    const int n = level_index(level);
    HiddenRuleItems items;
    items.legality = n >= 1;
    items.transition = n >= 2;
    items.terminal_reward = n >= 3;
    items.object_roles = n >= 4;
    items.game_structure = n >= 5;
    return items;
}

std::string_view to_string(RuleKnowledgeLevel level) noexcept {
    switch (level) {
    case RuleKnowledgeLevel::R0:
        return "R0";
    case RuleKnowledgeLevel::R1:
        return "R1";
    case RuleKnowledgeLevel::R2:
        return "R2";
    case RuleKnowledgeLevel::R3:
        return "R3";
    case RuleKnowledgeLevel::R4:
        return "R4";
    case RuleKnowledgeLevel::R5:
        return "R5";
    }
    return "R0";
}

RuleKnowledgeLevel parse_rule_knowledge_level(std::string_view text) {
    // 完全一致だけを認める。部分一致や大文字小文字の揺れは拒否する。
    constexpr RuleKnowledgeLevel levels[] = {
        RuleKnowledgeLevel::R0, RuleKnowledgeLevel::R1, RuleKnowledgeLevel::R2,
        RuleKnowledgeLevel::R3, RuleKnowledgeLevel::R4, RuleKnowledgeLevel::R5,
    };
    for (const RuleKnowledgeLevel level : levels) {
        if (to_string(level) == text)
            return level;
    }
    throw std::invalid_argument("知識段階は R0 から R5 のいずれかです");
}

bool allows_belief_update(EvaluationPhase phase) noexcept {
    // Frozenは純粋な棋力評価のため、信念を変えない。
    return phase != EvaluationPhase::Frozen;
}

bool is_counterexample(const RuleObservation& observation) noexcept {
    return observation.predicted_legal != observation.actual_legal;
}

namespace {

/* {
  "責務": {"validate_config": "信念の設定が事前分布と確定判定の値域に入るかを検査する"},
  "処理": ["事前分布の擬似件数が有限で正かを見る", "確定の幅が0より大きく0.5未満かを見る"],
  "引数": {"config": "検査する設定"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "値域の外にある場合"}
} */
void validate_config(const RuleBeliefConfig& config) {
    if (!std::isfinite(config.prior_legal) || !std::isfinite(config.prior_illegal) || config.prior_legal <= 0.0 ||
        config.prior_illegal <= 0.0)
        throw std::invalid_argument("事前分布の擬似件数は有限で正である必要があります");
    if (!std::isfinite(config.confirm_tail) || config.confirm_tail <= 0.0 || config.confirm_tail >= 0.5)
        throw std::invalid_argument("確定の幅は0より大きく0.5未満である必要があります");
}

} // namespace

RuleBelief::RuleBelief(RuleBeliefConfig config) : config_(config) {
    validate_config(config_);
}

bool RuleBelief::observe(bool actual_legal, bool predicted_legal, EvaluationPhase phase) {
    if (!allows_belief_update(phase))
        throw std::logic_error("Frozen段階では規則の信念を更新できません");
    // 実際の合法性を件数へ加える。
    if (actual_legal)
        ++legal_count_;
    else
        ++illegal_count_;
    // 予測と食い違った場合だけ、食い違い件数を増やす。
    const bool contradicted = actual_legal != predicted_legal;
    if (contradicted)
        ++contradiction_count_;
    return contradicted;
}

double RuleBelief::probability_legal() const noexcept {
    // Beta事後分布の平均。事前分布の擬似件数は正であることを構築時に検査している。
    const double legal = config_.prior_legal + static_cast<double>(legal_count_);
    const double total =
        config_.prior_legal + config_.prior_illegal + static_cast<double>(legal_count_ + illegal_count_);
    return legal / total;
}

RuleStatus RuleBelief::status() const noexcept {
    const std::uint64_t evidence = evidence_count();
    if (evidence == 0)
        return RuleStatus::Unknown;
    // 件数の下限を満たし、事後平均が両端の幅の外にある時だけ確定とする。
    const double p = probability_legal();
    const bool decided = p <= config_.confirm_tail || p >= 1.0 - config_.confirm_tail;
    if (evidence >= config_.confirm_min_evidence && decided)
        return RuleStatus::Confirmed;
    return RuleStatus::Uncertain;
}

std::uint64_t RuleBelief::evidence_count() const noexcept {
    return legal_count_ + illegal_count_;
}

std::uint64_t RuleBelief::contradiction_count() const noexcept {
    return contradiction_count_;
}

const RuleBeliefConfig& RuleBelief::config() const noexcept {
    return config_;
}

void CounterexampleStore::add(RuleObservation observation) {
    // 食い違いの有無にかかわらず保存する。失敗した行動も学習上の価値が高い。
    records_.push_back(std::move(observation));
}

const std::vector<RuleObservation>& CounterexampleStore::records() const noexcept {
    return records_;
}

std::vector<RuleObservation> CounterexampleStore::counterexamples() const {
    std::vector<RuleObservation> result;
    for (const RuleObservation& observation : records_) {
        if (is_counterexample(observation))
            result.push_back(observation);
    }
    return result;
}

} // namespace kadoka::game_discovery
