#undef NDEBUG
#include "kadoka/runtime/resource_economy.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace kadoka::shogi::runtime;

namespace {

// 2 つの実数が十分近いかを調べる
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-9;
}

// 例外 std::invalid_argument が送出されるかを調べる
template <typename F> bool throws_invalid_argument(F&& f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

ClockState sudden(std::chrono::milliseconds remaining, int turns = 30) {
    ClockState clock;
    clock.control = EconomyTimeControl::SuddenDeath;
    clock.remaining_main = remaining;
    clock.estimated_turns_remaining = turns;
    return clock;
}

} // namespace

int main() {
    const EconomyConfig config{};

    {
        assert(near(hp_from_eval(0, false, config), 50.0));
        assert(near(hp_from_eval(0, true, config), 0.0));
        assert(hp_from_eval(5000, false, config) > 99.0);
        assert(hp_from_eval(-5000, false, config) < 1.0);
        assert(hp_from_eval(-5000, false, config) >= 0.0);
        EconomyConfig bad = config;
        bad.hp_eval_scale_cp = 0.0;
        assert(throws_invalid_argument([&] { (void)hp_from_eval(0, false, bad); }));
    }

    {
        assert(usable_think_time(sudden(60000ms), config) == std::optional<std::chrono::milliseconds>(1993ms));
        ClockState inc = sudden(60000ms);
        inc.control = EconomyTimeControl::Increment;
        inc.increment = 1000ms;
        assert(usable_think_time(inc, config) == std::optional<std::chrono::milliseconds>(2993ms));
        ClockState byo = sudden(0ms);
        byo.control = EconomyTimeControl::Byoyomi;
        byo.byoyomi = 30000ms;
        assert(usable_think_time(byo, config) == std::optional<std::chrono::milliseconds>(29800ms));
        byo.remaining_main = 60000ms;
        assert(usable_think_time(byo, config) == std::optional<std::chrono::milliseconds>(31993ms));
        ClockState inf = sudden(60000ms);
        inf.control = EconomyTimeControl::Unlimited;
        assert(!usable_think_time(inf, config).has_value());
        assert(!hard_turn_limit(inf, config).has_value());
    }

    {
        assert(hard_turn_limit(sudden(60000ms), config) == std::optional<std::chrono::milliseconds>(59800ms));
        ClockState byo = sudden(60000ms);
        byo.control = EconomyTimeControl::Byoyomi;
        byo.byoyomi = 30000ms;
        assert(hard_turn_limit(byo, config) == std::optional<std::chrono::milliseconds>(89800ms));
        byo.remaining_main = 0ms;
        byo.byoyomi = 30000ms;
        assert(hard_turn_limit(byo, config) == std::optional<std::chrono::milliseconds>(29800ms));
    }

    {
        const MpReserve reserve = make_mp_reserve(sudden(6000ms), config);
        assert(near(reserve.mp, 580.0));
        assert(near(make_mp_reserve(sudden(60000ms), config).mp, 1000.0));
        ClockState inc = sudden(6000ms);
        inc.control = EconomyTimeControl::Increment;
        inc.increment = 1000ms;
        assert(near(make_mp_reserve(inc, config).income_per_turn, 100.0));
        ClockState inf = sudden(0ms);
        inf.control = EconomyTimeControl::Unlimited;
        assert(near(make_mp_reserve(inf, config).mp, 1000.0));
        EconomyConfig bad = config;
        bad.ms_per_mp = 0.0;
        assert(throws_invalid_argument([&] { (void)make_mp_reserve(sudden(6000ms), bad); }));
    }

    {
        MpReserve reserve{100.0, 150.0, 80.0};
        assert(!reserve.spend(120.0));
        assert(near(reserve.mp, 100.0));
        assert(reserve.spend(30.0));
        assert(near(reserve.mp, 70.0));
        reserve.refund(200.0);
        assert(near(reserve.mp, 150.0));
        reserve.add_income();
        assert(near(reserve.mp, 150.0));
    }

    {
        const std::vector<CostObservation> obs{
            CostObservation{10.0, 200ms},
            CostObservation{20.0, 600ms},
            CostObservation{0.0, 999ms},
        };
        assert(near(calibrate_ms_per_mp(obs, 10.0), 800.0 / 30.0));
        assert(near(calibrate_ms_per_mp({}, 10.0), 10.0));
        assert(throws_invalid_argument([] { (void)calibrate_ms_per_mp({}, 0.0); }));
    }

    {
        assert(near(target_reserve_mp(0, config), 600.0));
        assert(near(target_reserve_mp(40, config), 400.0));
        assert(near(target_reserve_mp(100, config), 100.0));
        assert(near(target_reserve_mp(200, config), 100.0));
        assert(near(target_reserve_mp(-5, config), 600.0));
    }

    {
        SituationInput calm;
        calm.hp = 50.0;
        assert(detect_situation(calm, config) == SituationFlag::Normal);
        SituationInput low = calm;
        low.hp = 25.0;
        assert(detect_situation(low, config) == SituationFlag::Crisis);
        SituationInput drop = calm;
        drop.delta_hp = -25.0;
        assert(detect_situation(drop, config) == SituationFlag::Crisis);
        SituationInput unsure = calm;
        unsure.uncertainty = 0.6;
        assert(detect_situation(unsure, config) == SituationFlag::Crisis);
        SituationInput mate = calm;
        mate.hp = 10.0;
        mate.mate_signal = true;
        assert(detect_situation(mate, config) == SituationFlag::Opportunity);
        SituationInput gain = calm;
        gain.decisive_gain = true;
        assert(detect_situation(gain, config) == SituationFlag::Opportunity);
    }

    {
        assert(estimate_turns_remaining(0, config) == 80);
        assert(estimate_turns_remaining(159, config) == 1);
        assert(estimate_turns_remaining(200, config) == 1);
    }

    {
        assert(to_string(SkillId::DeepSearch) == "deep_search");
        assert(to_string(SkillId::AllIn) == "all_in");
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        assert(registry.list().size() == 6);
        assert(near(registry.find(SkillId::DeepSearch)->cost.mp, 120.0));
        assert(near(registry.find(SkillId::TacticalEmergency)->cost.mp, 180.0));
        assert(registry.find(SkillId::AllIn)->consumes_all_mp);
        SkillRegistry local;
        local.add(
            SkillDefinition{SkillId::WideScan, "v0", ResourceCost{80.0, {}, {}, {}}, SituationFlag::Normal, false});
        assert(throws_invalid_argument([&] {
            local.add(
                SkillDefinition{SkillId::WideScan, "v0", ResourceCost{80.0, {}, {}, {}}, SituationFlag::Normal, false});
        }));
        assert(throws_invalid_argument([&] {
            local.add(SkillDefinition{SkillId::ReEvaluate, "v0", ResourceCost{-1.0, {}, {}, {}}, SituationFlag::Normal,
                                      false});
        }));
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        const SkillRunLimit deep = make_run_limit(registry.find(SkillId::DeepSearch)->cost, config);
        assert(deep.max_wall == 1200ms);
        ResourceCost capped{120.0, {}, 500ms, {}};
        assert(make_run_limit(capped, config).max_wall == 500ms);
        assert(check_hard_clock(deep, sudden(6000ms), config) == GuardVerdict::Allowed);
        assert(check_hard_clock(deep, sudden(1000ms), config) == GuardVerdict::DeadlineRisk);
        ClockState inf = sudden(0ms);
        inf.control = EconomyTimeControl::Unlimited;
        assert(check_hard_clock(deep, inf, config) == GuardVerdict::Unlimited);
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        SkillResourceManager normal_manager(registry, config, MpReserve{700.0, 1000.0, 0.0});
        const SkillGrant blocked =
            normal_manager.request(SkillId::DeepSearch, sudden(60000ms), SituationFlag::Normal, 0);
        assert(!blocked.granted);
        assert(blocked.reason == SkillGrant::Reason::ReserveBlocked);
        assert(normal_manager.telemetry().denied_requests == 1);

        const SkillGrant free_grant =
            normal_manager.request(SkillId::Normal, sudden(60000ms), SituationFlag::Normal, 0);
        assert(free_grant.granted);
        assert(near(free_grant.reserved_mp, 0.0));

        const SkillGrant crisis =
            normal_manager.request(SkillId::DeepSearch, sudden(60000ms), SituationFlag::Crisis, 0);
        assert(crisis.granted);
        assert(near(normal_manager.reserve().mp, 580.0));
        assert(normal_manager.telemetry().reserve_violations == 1);
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        SkillResourceManager manager(registry, config, MpReserve{1000.0, 1000.0, 0.0});
        assert(manager.request(SkillId::DeepSearch, sudden(60000ms), SituationFlag::Normal, 0).granted);
        assert(manager.request(SkillId::WideScan, sudden(60000ms), SituationFlag::Normal, 0).granted);
        const SkillGrant capped = manager.request(SkillId::ReEvaluate, sudden(60000ms), SituationFlag::Crisis, 0);
        assert(!capped.granted);
        assert(capped.reason == SkillGrant::Reason::ChainCapReached);
        manager.begin_turn();
        assert(manager.request(SkillId::ReEvaluate, sudden(60000ms), SituationFlag::Crisis, 0).granted);
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        SkillResourceManager poor(registry, config, MpReserve{50.0, 1000.0, 0.0});
        const SkillGrant grant = poor.request(SkillId::DeepSearch, sudden(60000ms), SituationFlag::Crisis, 0);
        assert(grant.reason == SkillGrant::Reason::InsufficientMp);

        SkillResourceManager hurry(registry, config, MpReserve{1000.0, 1000.0, 0.0});
        const SkillGrant late = hurry.request(SkillId::DeepSearch, sudden(1000ms), SituationFlag::Crisis, 0);
        assert(late.reason == SkillGrant::Reason::DeadlineRisk);

        const SkillRegistry empty;
        SkillResourceManager empty_registry(empty, config, MpReserve{1000.0, 1000.0, 0.0});
        assert(empty_registry.request(SkillId::Normal, sudden(60000ms), SituationFlag::Normal, 0).reason ==
               SkillGrant::Reason::UnknownSkill);
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        SkillResourceManager all_in(registry, config, MpReserve{300.0, 1000.0, 0.0});
        const SkillGrant grant = all_in.request(SkillId::AllIn, sudden(60000ms), SituationFlag::Opportunity, 0);
        assert(grant.granted);
        assert(near(grant.reserved_mp, 300.0));
        assert(near(all_in.reserve().mp, 0.0));
        assert(all_in.telemetry().reserve_violations == 1);
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        SkillResourceManager manager(registry, config, MpReserve{1000.0, 1000.0, 0.0});
        const SkillGrant grant = manager.request(SkillId::DeepSearch, sudden(60000ms), SituationFlag::Crisis, 0);
        manager.finish(grant, 600ms);
        assert(near(manager.reserve().mp, 940.0));
        assert(near(manager.telemetry().mp_spent_total, 60.0));
        assert(near(manager.telemetry().mp_spent_by_skill[static_cast<std::size_t>(SkillId::DeepSearch)], 60.0));
        assert(near(manager.telemetry().emergency_spend, 60.0));
        assert(manager.observations().size() == 1);
        assert(near(calibrate_ms_per_mp(manager.observations(), 10.0), 5.0));
    }

    {
        const SkillRegistry registry = SkillRegistry::make_v0();
        PolicyInput base;
        base.situation = SituationFlag::Normal;
        base.hp = 50.0;
        base.uncertainty = 0.1;
        base.candidate_gap_cp = 100.0;
        base.mp_available = 1000.0;
        base.target_reserve = 600.0;
        base.estimated_turns_remaining = 30;

        assert(choose_skill_v0(base, registry, config) == SkillId::Normal);
        PolicyInput close = base;
        close.candidate_gap_cp = 10.0;
        assert(choose_skill_v0(close, registry, config) == SkillId::WideScan);
        PolicyInput close_poor = close;
        close_poor.mp_available = 500.0;
        assert(choose_skill_v0(close_poor, registry, config) == SkillId::Normal);

        PolicyInput unsure = base;
        unsure.situation = SituationFlag::Crisis;
        unsure.uncertainty = 0.6;
        assert(choose_skill_v0(unsure, registry, config) == SkillId::ReEvaluate);
        PolicyInput low_hp = base;
        low_hp.situation = SituationFlag::Crisis;
        low_hp.hp = 20.0;
        assert(choose_skill_v0(low_hp, registry, config) == SkillId::TacticalEmergency);
        PolicyInput crisis_poor = base;
        crisis_poor.situation = SituationFlag::Crisis;
        crisis_poor.mp_available = 500.0;
        assert(choose_skill_v0(crisis_poor, registry, config) == SkillId::DeepSearch);

        PolicyInput opportunity = base;
        opportunity.situation = SituationFlag::Opportunity;
        assert(choose_skill_v0(opportunity, registry, config) == SkillId::TacticalEmergency);
        opportunity.estimated_turns_remaining = 2;
        assert(choose_skill_v0(opportunity, registry, config) == SkillId::AllIn);
        opportunity.mp_available = 0.0;
        assert(choose_skill_v0(opportunity, registry, config) == SkillId::Normal);

        PolicyInput no_chain = close;
        no_chain.chain_available = false;
        assert(choose_skill_v0(no_chain, registry, config) == SkillId::Normal);
        PolicyInput no_guard = unsure;
        no_guard.clock_guard_ok = false;
        assert(choose_skill_v0(no_guard, registry, config) == SkillId::Normal);
    }

    {
        // MANA_EMPTY は予約後の MP が 0 になった最初の手数で記録される（#394）
        const SkillRegistry registry = SkillRegistry::make_v0();
        const EconomyConfig config{};
        MpReserve reserve;
        reserve.mp = 200.0;
        reserve.max_mp = 1000.0;
        SkillResourceManager manager(registry, config, reserve);
        const ClockState clock = sudden(10min);
        manager.begin_turn();
        assert(manager.request(SkillId::DeepSearch, clock, SituationFlag::Opportunity, 10).granted);
        assert(!manager.telemetry().mana_empty_ply.has_value());
        manager.begin_turn();
        assert(manager.request(SkillId::AllIn, clock, SituationFlag::Opportunity, 12).granted);
        assert(manager.telemetry().mana_empty_ply.has_value());
        assert(*manager.telemetry().mana_empty_ply == 12);
    }

    {
        // Pure/Reference の参照名は #317 の名称に従い、Normal は参照名を持たない（#394）
        assert(!pure_reference_name(SkillId::Normal).has_value());
        assert(*pure_reference_name(SkillId::DeepSearch) == "pure_skill_deep_search_v1");
        assert(*pure_reference_name(SkillId::WideScan) == "pure_skill_wide_scan_v1");
        assert(*pure_reference_name(SkillId::TacticalEmergency) == "pure_skill_tactical_emergency_v1");
        assert(*pure_reference_name(SkillId::ReEvaluate) == "pure_skill_re_evaluate_v1");
        assert(*pure_reference_name(SkillId::AllIn) == "pure_all_in_budget_v1");
        assert(kPureMpSchedulerName == "pure_mp_scheduler_v1");
        assert(kPureHpTriggerName == "pure_hp_trigger_v1");
    }

    return 0;
}
