#undef NDEBUG
#include "kadoka/sennichite_objective.hpp"

#include <cassert>
#include <cmath>
#include <stdexcept>

using namespace kadoka::shogi;

namespace {

bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

template <typename Fn> bool throws_invalid_argument(Fn fn) {
    try {
        static_cast<void>(fn());
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

} // namespace

int main() {
    // 先手と後手で目的関数が切り替わり、先手には千日手の評価がない。
    {
        const ObjectiveProfile sente = select_objective(Color::Black, GoteSennichitePolicy::Strict);
        const ObjectiveProfile gote = select_objective(Color::White, GoteSennichitePolicy::Strict);
        assert(!sente.repetition_preference);
        assert(near(sente.w_draw, 0.0));
        assert(gote.repetition_preference);
        assert(gote.w_draw > gote.w_win);
        assert(gote.w_draw > 0.0);
    }

    // STRICT と PRACTICAL で強制勝ちの扱いが異なる。先手は方針の影響を受けない。
    {
        assert(select_objective(Color::White, GoteSennichitePolicy::Strict).keep_forced_win);
        assert(!select_objective(Color::White, GoteSennichitePolicy::Practical).keep_forced_win);
        assert(!select_objective(Color::Black, GoteSennichitePolicy::Strict).keep_forced_win);
        assert(!select_objective(Color::Black, GoteSennichitePolicy::Practical).keep_forced_win);
    }

    // 先手の効用は、千日手の確率と補正項の影響を受けない。
    {
        const ObjectiveProfile sente = select_objective(Color::Black, GoteSennichitePolicy::Strict);
        const OutcomeProbabilities outcome{0.3, 0.6, 0.1};
        const DrawBonuses bonuses{0.4, 0.4, 0.2, 0.2};
        const DrawBonuses none{};
        assert(near(objective_utility(sente, outcome, bonuses), 0.3 - 0.1));
        assert(near(objective_utility(sente, outcome, none), objective_utility(sente, outcome, bonuses)));
    }

    // 後手の効用は、千日手の確率と補正項を正しく加減する。
    {
        const ObjectiveProfile gote = select_objective(Color::White, GoteSennichitePolicy::Strict);
        const OutcomeProbabilities outcome{0.0, 1.0, 0.0};
        assert(near(objective_utility(gote, outcome, DrawBonuses{}), gote.w_draw));
        const DrawBonuses bonuses{0.1, 0.2, 0.3, 0.05};
        assert(near(objective_utility(gote, outcome, bonuses), gote.w_draw + 0.1 + 0.2 - 0.3 - 0.05));
    }

    // 連続王手の反則を通常の引き分けとして扱わない。反則は最優先で分類される。
    {
        const CycleMetrics violation{0.9, 0.0, true, true};
        assert(classify_cycle(violation) == CycleQuality::IllegalPerpetualCheck);
        assert(near(cycle_quality_score(violation), 0.9 - 1.0));
    }

    // サイクルの分類が 5 種類の判定順に従う。
    {
        assert(classify_cycle(CycleMetrics{0.5, 0.0, false, false}) == CycleQuality::Forced);
        assert(classify_cycle(CycleMetrics{0.9, 0.1, true, false}) == CycleQuality::Stable);
        assert(classify_cycle(CycleMetrics{0.4, 0.2, true, false}) == CycleQuality::Fragile);
        assert(classify_cycle(CycleMetrics{0.1, 0.6, true, false}) == CycleQuality::LosingCycle);
    }

    // Draw Funnel の値は本文の式どおりに計算する。
    {
        const DrawFunnelInputs inputs{0.8, 0.6, 0.5, 0.3, 0.2};
        assert(near(draw_funnel_value(inputs), 0.8 + 0.6 + 0.5 - 0.3 - 0.2));
    }

    // 不正な入力は std::invalid_argument で拒否する。
    {
        assert(throws_invalid_argument([] {
            return objective_utility(select_objective(Color::White, GoteSennichitePolicy::Strict),
                                     OutcomeProbabilities{0.5, 0.5, 0.5}, DrawBonuses{});
        }));
        assert(throws_invalid_argument([] {
            return objective_utility(select_objective(Color::White, GoteSennichitePolicy::Strict),
                                     OutcomeProbabilities{0.2, 0.2, 0.6}, DrawBonuses{-0.1, 0.0, 0.0, 0.0});
        }));
        assert(throws_invalid_argument([] { return classify_cycle(CycleMetrics{1.5, 0.0, true, false}); }));
        assert(
            throws_invalid_argument([] { return cycle_quality_score(CycleMetrics{0.5, std::nan(""), true, false}); }));
        assert(throws_invalid_argument([] { return draw_funnel_value(DrawFunnelInputs{0.1, 0.1, 0.1, 1.2, 0.1}); }));
    }

    return 0;
}
