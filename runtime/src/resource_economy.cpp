#include "kadoka/runtime/resource_economy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::runtime {

namespace {

using Millis = std::chrono::milliseconds;

/*
{
  "責務": "負の時間を 0 に丸める",
  "引数": {"value": "丸める時間"},
  "戻り値": "0 以上の時間"
}
*/
Millis non_negative(Millis value) noexcept {
    return value < Millis::zero() ? Millis::zero() : value;
}

/*
{
  "責務": "MP 換算係数 ms_per_mp が正であることを確かめる",
  "エラー": "ms_per_mp が 0 以下の場合は std::invalid_argument"
}
*/
void require_positive_conversion(const EconomyConfig& config) {
    if (config.ms_per_mp <= 0.0) {
        throw std::invalid_argument("ms_per_mp must be positive");
    }
}

/*
{
  "責務": "残り手数を 1 以上に丸める",
  "引数": {"turns": "残り手数"},
  "戻り値": "1 以上の手数"
}
*/
int clamped_turns(int turns) noexcept {
    return std::max(1, turns);
}

} // namespace

double hp_from_eval(int eval_cp, bool forced_mate_against, const EconomyConfig& config) {
    if (config.hp_eval_scale_cp <= 0.0 || config.hp_max <= 0.0) {
        throw std::invalid_argument("hp_eval_scale_cp and hp_max must be positive");
    }
    if (forced_mate_against) {
        return 0.0;
    }
    const double x = static_cast<double>(eval_cp) / config.hp_eval_scale_cp;
    const double hp = config.hp_max / (1.0 + std::exp(-x));
    return std::clamp(hp, 0.0, config.hp_max);
}

std::optional<Millis> usable_think_time(const ClockState& clock, const EconomyConfig& config) {
    if (clock.control == EconomyTimeControl::Unlimited) {
        return std::nullopt;
    }
    const int turns = clamped_turns(clock.estimated_turns_remaining);
    const Millis spare = non_negative(clock.remaining_main - config.safety_margin);
    Millis per_turn = Millis::zero();
    switch (clock.control) {
    case EconomyTimeControl::SuddenDeath:
        per_turn = spare / turns;
        break;
    case EconomyTimeControl::Increment:
        per_turn = spare / turns + clock.increment;
        break;
    case EconomyTimeControl::Byoyomi:
        if (clock.remaining_main > config.safety_margin) {
            per_turn = spare / turns + clock.byoyomi;
        } else {
            per_turn = non_negative(clock.byoyomi - config.safety_margin);
        }
        break;
    case EconomyTimeControl::Unlimited:
        return std::nullopt;
    }
    return non_negative(per_turn);
}

std::optional<Millis> hard_turn_limit(const ClockState& clock, const EconomyConfig& config) {
    if (clock.control == EconomyTimeControl::Unlimited) {
        return std::nullopt;
    }
    Millis limit = clock.remaining_main - config.safety_margin;
    if (clock.control == EconomyTimeControl::Byoyomi) {
        limit += clock.byoyomi;
    }
    return non_negative(limit);
}

bool MpReserve::can_spend(double amount) const noexcept {
    return amount >= 0.0 && amount <= mp;
}

bool MpReserve::spend(double amount) noexcept {
    if (!can_spend(amount)) {
        return false;
    }
    mp -= amount;
    return true;
}

void MpReserve::refund(double amount) noexcept {
    if (amount <= 0.0) {
        return;
    }
    mp = std::min(max_mp, mp + amount);
}

void MpReserve::add_income() noexcept {
    refund(income_per_turn);
}

MpReserve make_mp_reserve(const ClockState& clock, const EconomyConfig& config) {
    if (clock.control == EconomyTimeControl::Unlimited) {
        return MpReserve{config.mp_max, config.mp_max, 0.0};
    }
    require_positive_conversion(config);
    const Millis spare = non_negative(clock.remaining_main - config.safety_margin);
    Millis income = Millis::zero();
    if (clock.control == EconomyTimeControl::Increment) {
        income = clock.increment;
    } else if (clock.control == EconomyTimeControl::Byoyomi) {
        income = clock.byoyomi;
    }
    const double mp = std::clamp(static_cast<double>(spare.count()) / config.ms_per_mp, 0.0, config.mp_max);
    const double income_mp = std::max(0.0, static_cast<double>(income.count()) / config.ms_per_mp);
    return MpReserve{mp, config.mp_max, income_mp};
}

double calibrate_ms_per_mp(const std::vector<CostObservation>& observations, double fallback) {
    if (fallback <= 0.0) {
        throw std::invalid_argument("fallback must be positive");
    }
    double total_ms = 0.0;
    double total_mp = 0.0;
    for (const CostObservation& observation : observations) {
        if (observation.mp <= 0.0) {
            continue;
        }
        total_ms += static_cast<double>(observation.actual.count());
        total_mp += observation.mp;
    }
    if (total_mp <= 0.0) {
        return fallback;
    }
    const double value = total_ms / total_mp;
    return value > 0.0 ? value : fallback;
}

double target_reserve_mp(int ply, const EconomyConfig& config) {
    const int clamped_ply = std::max(0, ply);
    const double raw = config.reserve_start_fraction - config.reserve_decay_per_ply * clamped_ply;
    const double fraction = std::max(config.reserve_floor_fraction, std::min(config.reserve_start_fraction, raw));
    return fraction * config.mp_max;
}

SituationFlag detect_situation(const SituationInput& input, const EconomyConfig& config) {
    if (input.mate_signal || input.decisive_gain) {
        return SituationFlag::Opportunity;
    }
    const bool crisis = input.hp <= config.crisis_hp_threshold || input.delta_hp <= config.crisis_delta_hp_threshold ||
                        input.uncertainty >= config.uncertainty_threshold;
    return crisis ? SituationFlag::Crisis : SituationFlag::Normal;
}

int estimate_turns_remaining(int ply, const EconomyConfig& config) {
    const int remaining_plies = config.expected_total_plies - std::max(0, ply);
    return clamped_turns((remaining_plies + 1) / 2);
}

std::string_view to_string(SkillId id) noexcept {
    switch (id) {
    case SkillId::Normal:
        return "normal";
    case SkillId::DeepSearch:
        return "deep_search";
    case SkillId::WideScan:
        return "wide_scan";
    case SkillId::TacticalEmergency:
        return "tactical_emergency";
    case SkillId::ReEvaluate:
        return "re_evaluate";
    case SkillId::AllIn:
        return "all_in";
    }
    return "";
}

std::optional<std::string_view> pure_reference_name(SkillId id) noexcept {
    switch (id) {
    case SkillId::Normal:
        return std::nullopt;
    case SkillId::DeepSearch:
        return "pure_skill_deep_search_v1";
    case SkillId::WideScan:
        return "pure_skill_wide_scan_v1";
    case SkillId::TacticalEmergency:
        return "pure_skill_tactical_emergency_v1";
    case SkillId::ReEvaluate:
        return "pure_skill_re_evaluate_v1";
    case SkillId::AllIn:
        return "pure_all_in_budget_v1";
    }
    return std::nullopt;
}

void SkillRegistry::add(SkillDefinition def) {
    if (def.cost.mp < 0.0) {
        throw std::invalid_argument("skill cost mp must not be negative");
    }
    if (find(def.id) != nullptr) {
        throw std::invalid_argument("skill is already registered");
    }
    defs_.push_back(std::move(def));
}

const SkillDefinition* SkillRegistry::find(SkillId id) const noexcept {
    for (const SkillDefinition& def : defs_) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

std::vector<SkillDefinition> SkillRegistry::list() const {
    return defs_;
}

SkillRegistry SkillRegistry::make_v0() {
    SkillRegistry registry;
    registry.add(SkillDefinition{SkillId::Normal, "v0", ResourceCost{0.0, {}, {}, {}}, SituationFlag::Normal, false});
    registry.add(
        SkillDefinition{SkillId::DeepSearch, "v0", ResourceCost{120.0, {}, {}, {}}, SituationFlag::Crisis, false});
    registry.add(
        SkillDefinition{SkillId::WideScan, "v0", ResourceCost{80.0, {}, {}, {}}, SituationFlag::Normal, false});
    registry.add(SkillDefinition{SkillId::TacticalEmergency, "v0", ResourceCost{180.0, {}, {}, {}},
                                 SituationFlag::Opportunity, false});
    registry.add(
        SkillDefinition{SkillId::ReEvaluate, "v0", ResourceCost{45.0, {}, {}, {}}, SituationFlag::Crisis, false});
    registry.add(
        SkillDefinition{SkillId::AllIn, "v0", ResourceCost{0.0, {}, {}, {}}, SituationFlag::Opportunity, true});
    return registry;
}

SkillRunLimit make_run_limit(const ResourceCost& cost, const EconomyConfig& config) {
    require_positive_conversion(config);
    const auto from_mp = Millis(static_cast<std::int64_t>(std::llround(cost.mp * config.ms_per_mp)));
    SkillRunLimit limit;
    limit.max_wall = cost.time_cap.has_value() ? std::min(from_mp, *cost.time_cap) : from_mp;
    limit.node_cap = cost.node_cap;
    return limit;
}

GuardVerdict check_hard_clock(const SkillRunLimit& limit, const ClockState& clock, const EconomyConfig& config) {
    const std::optional<Millis> hard = hard_turn_limit(clock, config);
    if (!hard.has_value()) {
        return GuardVerdict::Unlimited;
    }
    return limit.max_wall > *hard ? GuardVerdict::DeadlineRisk : GuardVerdict::Allowed;
}

SkillResourceManager::SkillResourceManager(const SkillRegistry& registry, const EconomyConfig& config,
                                           MpReserve reserve)
    : registry_(registry), config_(config), reserve_(reserve) {
    require_positive_conversion(config_);
}

void SkillResourceManager::begin_turn() noexcept {
    chain_used_ = 0;
}

SkillGrant SkillResourceManager::request(SkillId id, const ClockState& clock, SituationFlag situation, int ply) {
    SkillGrant grant;
    grant.id = id;
    grant.situation = situation;
    grant.ply = ply;

    const auto deny = [&](SkillGrant::Reason reason) {
        ++telemetry_.denied_requests;
        grant.granted = false;
        grant.reason = reason;
        return grant;
    };

    const SkillDefinition* def = registry_.find(id);
    if (def == nullptr) {
        return deny(SkillGrant::Reason::UnknownSkill);
    }

    if (id == SkillId::Normal) {
        grant.granted = true;
        grant.reason = SkillGrant::Reason::Granted;
        grant.limit.max_wall = usable_think_time(clock, config_).value_or(Millis::zero());
        return grant;
    }

    if (chain_used_ >= config_.max_skill_chain) {
        return deny(SkillGrant::Reason::ChainCapReached);
    }

    const double mp_cost = def->consumes_all_mp ? reserve_.mp : def->cost.mp;
    if (mp_cost <= 0.0) {
        return deny(SkillGrant::Reason::InsufficientMp);
    }

    ResourceCost cost = def->cost;
    cost.mp = mp_cost;
    const SkillRunLimit limit = make_run_limit(cost, config_);
    if (check_hard_clock(limit, clock, config_) == GuardVerdict::DeadlineRisk) {
        return deny(SkillGrant::Reason::DeadlineRisk);
    }

    if (!reserve_.can_spend(mp_cost)) {
        return deny(SkillGrant::Reason::InsufficientMp);
    }

    const bool breaks_reserve = reserve_.mp - mp_cost < target_reserve_mp(ply, config_);
    if (breaks_reserve && situation == SituationFlag::Normal) {
        return deny(SkillGrant::Reason::ReserveBlocked);
    }

    if (!reserve_.spend(mp_cost)) {
        return deny(SkillGrant::Reason::InsufficientMp);
    }
    if (breaks_reserve) {
        ++telemetry_.reserve_violations;
    }
    if (!telemetry_.mana_empty_ply.has_value() && reserve_.mp <= 0.0) {
        telemetry_.mana_empty_ply = ply;
    }
    ++chain_used_;
    grant.granted = true;
    grant.reason = SkillGrant::Reason::Granted;
    grant.reserved_mp = mp_cost;
    grant.limit = limit;
    return grant;
}

void SkillResourceManager::finish(const SkillGrant& grant, std::chrono::milliseconds actual) {
    if (!grant.granted || grant.reserved_mp <= 0.0) {
        return;
    }
    const double used = std::min(grant.reserved_mp, static_cast<double>(actual.count()) / config_.ms_per_mp);
    reserve_.refund(grant.reserved_mp - used);
    observations_.push_back(CostObservation{grant.reserved_mp, actual});

    telemetry_.mp_spent_total += used;
    telemetry_.mp_spent_by_skill[static_cast<std::size_t>(grant.id)] += used;
    telemetry_.mp_spent_by_phase[static_cast<std::size_t>(phase_of_ply(grant.ply))] += used;
    if (grant.situation == SituationFlag::Crisis) {
        telemetry_.emergency_spend += used;
    } else if (grant.situation == SituationFlag::Opportunity) {
        telemetry_.opportunity_spend += used;
    }
}

const MpReserve& SkillResourceManager::reserve() const noexcept {
    return reserve_;
}

const EconomyTelemetry& SkillResourceManager::telemetry() const noexcept {
    return telemetry_;
}

const std::vector<CostObservation>& SkillResourceManager::observations() const noexcept {
    return observations_;
}

SkillId choose_skill_v0(const PolicyInput& input, const SkillRegistry& registry, const EconomyConfig& config) {
    if (!input.chain_available || !input.clock_guard_ok) {
        return SkillId::Normal;
    }

    const auto affordable = [&input, &registry](SkillId id, bool may_break_reserve) {
        const SkillDefinition* def = registry.find(id);
        if (def == nullptr) {
            return false;
        }
        const double cost = def->consumes_all_mp ? input.mp_available : def->cost.mp;
        if (cost <= 0.0 || cost > input.mp_available) {
            return false;
        }
        return may_break_reserve || input.mp_available - cost >= input.target_reserve;
    };

    switch (input.situation) {
    case SituationFlag::Opportunity:
        if (input.estimated_turns_remaining <= config.all_in_turns_remaining && affordable(SkillId::AllIn, true)) {
            return SkillId::AllIn;
        }
        if (affordable(SkillId::TacticalEmergency, true)) {
            return SkillId::TacticalEmergency;
        }
        if (affordable(SkillId::DeepSearch, true)) {
            return SkillId::DeepSearch;
        }
        return SkillId::Normal;
    case SituationFlag::Crisis:
        if (input.uncertainty >= config.uncertainty_threshold && affordable(SkillId::ReEvaluate, true)) {
            return SkillId::ReEvaluate;
        }
        if (input.hp <= config.crisis_hp_threshold && affordable(SkillId::TacticalEmergency, true)) {
            return SkillId::TacticalEmergency;
        }
        if (affordable(SkillId::DeepSearch, true)) {
            return SkillId::DeepSearch;
        }
        return SkillId::Normal;
    case SituationFlag::Normal:
        if (input.candidate_gap_cp <= config.close_candidate_gap_cp && affordable(SkillId::WideScan, false)) {
            return SkillId::WideScan;
        }
        return SkillId::Normal;
    }
    return SkillId::Normal;
}

GamePhase phase_of_ply(int ply) noexcept {
    // 仮の手数帯（Issue #394）。境界は 40 と 80
    if (ply <= 40) {
        return GamePhase::Opening;
    }
    if (ply <= 80) {
        return GamePhase::Middlegame;
    }
    return GamePhase::Endgame;
}

bool is_wasted_mana(const MpReserve& reserve, const EconomyConfig& config) {
    if (reserve.max_mp <= 0.0) {
        throw std::invalid_argument("max_mp must be positive");
    }
    // 終局時の残 MP 割合の閾値は仮の値（Issue #394）
    return reserve.mp / reserve.max_mp > config.wasted_mana_remaining_fraction;
}

bool activation_succeeded(int eval_before_cp, int eval_after_cp, const EconomyConfig& config) noexcept {
    // 改善量の閾値は仮の値（Issue #394）
    return eval_after_cp - eval_before_cp >= config.activation_gain_threshold_cp;
}

std::optional<double> skill_activation_success_rate(const std::vector<ActivationOutcome>& outcomes,
                                                    const EconomyConfig& config) {
    if (outcomes.empty()) {
        return std::nullopt;
    }
    const auto successes = std::count_if(outcomes.begin(), outcomes.end(), [&config](const ActivationOutcome& o) {
        return activation_succeeded(o.eval_before_cp, o.eval_after_cp, config);
    });
    return static_cast<double>(successes) / static_cast<double>(outcomes.size());
}

std::optional<double> value_gained_per_mp(const std::vector<ActivationOutcome>& outcomes) {
    double total_mp = 0.0;
    double total_gain = 0.0;
    for (const ActivationOutcome& outcome : outcomes) {
        if (outcome.mp_spent < 0.0) {
            throw std::invalid_argument("mp_spent must not be negative");
        }
        total_mp += outcome.mp_spent;
        total_gain += static_cast<double>(outcome.eval_after_cp - outcome.eval_before_cp);
    }
    if (total_mp <= 0.0) {
        return std::nullopt;
    }
    return total_gain / total_mp;
}

} // namespace kadoka::shogi::runtime
