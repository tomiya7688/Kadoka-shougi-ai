#undef NDEBUG
#include "kadoka/repetition.hpp"
#include "kadoka/sennichite_objective.hpp"

#include <cassert>
#include <cmath>
#include <span>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;

namespace {

bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) < 1e-9;
}

// 履歴の末尾に、玉だけが 4 手で元の局面へ戻る静かな手順を 1 回追加する。
void append_quiet_king_cycle(std::vector<Position>& history) {
    const auto play = [&history](Move move) { history.push_back(history.back().after_move(move)); };
    play(Move{Square{5, 9}, Square{4, 9}, PieceType::None, false});
    play(Move{Square{5, 1}, Square{4, 1}, PieceType::None, false});
    play(Move{Square{4, 9}, Square{5, 9}, PieceType::None, false});
    play(Move{Square{4, 1}, Square{5, 1}, PieceType::None, false});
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

    // 履歴から最新局面の出現回数とサイクルの長さを数える。履歴が空なら既定値。
    {
        const RepetitionState empty = build_repetition_state(std::span<const Position>{});
        assert(empty.occurrence_count == 0);
        assert(empty.cycle_length == 0);
        assert(empty.perpetual_check_status == RepetitionStatus::None);

        std::vector<Position> history{Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")};
        const RepetitionState initial = build_repetition_state(history);
        assert(initial.occurrence_count == 1);
        assert(initial.cycle_length == 0);
        assert(initial.side_to_move == Color::Black);

        append_quiet_king_cycle(history);
        append_quiet_king_cycle(history);
        const RepetitionState two = build_repetition_state(history);
        assert(two.occurrence_count == 3);
        assert(two.cycle_length == 4);
        assert(two.perpetual_check_status == RepetitionStatus::None);

        append_quiet_king_cycle(history);
        const RepetitionState three = build_repetition_state(history);
        assert(three.occurrence_count == 4);
        assert(three.cycle_length == 4);
        assert(three.side_to_move == Color::Black);
        assert(three.perpetual_check_status == RepetitionStatus::Draw);
    }

    // 局面の同一性は手数を無視し、手番と持駒を見る。
    {
        const Position a = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1");
        const Position same_ply = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 37");
        const Position other_side = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w - 1");
        assert(same_repetition_identity(a, same_ply));
        assert(!same_repetition_identity(a, other_side));
    }

    return 0;
}
