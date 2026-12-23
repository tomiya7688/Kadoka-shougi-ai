#include "kadoka/skill_check/skill_check_metrics.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::shogi::skill_check {

namespace {

/*
{
  "責務": { "ratio": "件数を分母で割った割合を求める。分母が 0 のときは値を作らない（Issue #335 の計測規則）" },
  "引数": { "count": "対象の件数", "total": "分母となる件数" },
  "戻り値": { "rate": "割合。分母が 0 なら std::nullopt" }
}
*/
std::optional<double> ratio(std::uint64_t count, std::uint64_t total) noexcept {
    if (total == 0) {
        return std::nullopt;
    }
    return static_cast<double>(count) / static_cast<double>(total);
}

} /* namespace */

std::string_view failure_kind_name(FailureKind kind) noexcept {
    switch (kind) {
        case FailureKind::BadLuckStreak:
            return "BAD_LUCK_STREAK";
        case FailureKind::SkillMisallocation:
            return "SKILL_MISALLOCATION";
        case FailureKind::CriticalWaste:
            return "CRITICAL_WASTE";
        case FailureKind::FumbleCatastrophe:
            return "FUMBLE_CATASTROPHE";
        case FailureKind::ToolDenialCollapse:
            return "TOOL_DENIAL_COLLAPSE";
        case FailureKind::Overrolling:
            return "OVERROLLING";
        case FailureKind::CheckSpam:
            return "CHECK_SPAM";
        case FailureKind::LuckDominatesSkill:
            return "LUCK_DOMINATES_SKILL";
        case FailureKind::SkillGrowthStagnation:
            return "SKILL_GROWTH_STAGNATION";
        case FailureKind::WrongCreditAssignment:
            return "WRONG_CREDIT_ASSIGNMENT";
        case FailureKind::DifficultyMisestimation:
            return "DIFFICULTY_MISESTIMATION";
        case FailureKind::ComputeSpikeCritical:
            return "COMPUTE_SPIKE_CRITICAL";
        case FailureKind::TimeManagementCheckFailure:
            return "TIME_MANAGEMENT_CHECK_FAILURE";
        case FailureKind::CharacterBuildOverfit:
            return "CHARACTER_BUILD_OVERFIT";
    }
    return "";
}

std::uint64_t SkillOutcomeCounts::total() const noexcept {
    return success + failure + critical + fumble;
}

std::optional<double> SkillOutcomeCounts::succeeded_rate() const noexcept {
    return ratio(success + critical, total());
}

std::optional<double> SkillOutcomeCounts::critical_rate() const noexcept {
    return ratio(critical, total());
}

std::optional<double> SkillOutcomeCounts::fumble_rate() const noexcept {
    return ratio(fumble, total());
}

void SkillOutcomeCounts::add(CheckOutcome outcome) noexcept {
    switch (outcome) {
        case CheckOutcome::Success:
            ++success;
            return;
        case CheckOutcome::Failure:
            ++failure;
            return;
        case CheckOutcome::Critical:
            ++critical;
            return;
        case CheckOutcome::Fumble:
            ++fumble;
            return;
    }
}

void SkillCheckMetrics::record_check(const CheckResult& result) {
    per_skill_[result.skill].add(result.outcome);
}

void SkillCheckMetrics::record_move(std::uint64_t check_count) noexcept {
    ++moves_;
    checks_ += check_count;
}

std::optional<SkillOutcomeCounts> SkillCheckMetrics::counts_for(const std::string& skill) const {
    const auto found = per_skill_.find(skill);
    if (found == per_skill_.end()) {
        return std::nullopt;
    }
    return found->second;
}

const std::map<std::string, SkillOutcomeCounts>& SkillCheckMetrics::per_skill() const noexcept {
    return per_skill_;
}

std::optional<double> SkillCheckMetrics::checks_per_move() const noexcept {
    return ratio(checks_, moves_);
}

std::uint64_t SkillCheckMetrics::moves() const noexcept {
    return moves_;
}

void LabelDistribution::add(const std::string& label) {
    ++counts_[label];
    ++total_;
}

std::uint64_t LabelDistribution::total() const noexcept {
    return total_;
}

std::size_t LabelDistribution::distinct() const noexcept {
    return counts_.size();
}

std::optional<double> LabelDistribution::entropy_nats() const {
    if (total_ == 0) {
        return std::nullopt;
    }
    double entropy = 0.0;
    const double total = static_cast<double>(total_);
    for (const auto& [label, count] : counts_) {
        const double p = static_cast<double>(count) / total;
        entropy -= p * std::log(p);
    }
    /* 1 種類だけのときは -1 * ln(1) = -0.0 になるため、符号を正に揃える。 */
    return entropy == 0.0 ? 0.0 : entropy;
}

const std::map<std::string, std::uint64_t>& LabelDistribution::counts() const noexcept {
    return counts_;
}

} /* namespace kadoka::shogi::skill_check */
