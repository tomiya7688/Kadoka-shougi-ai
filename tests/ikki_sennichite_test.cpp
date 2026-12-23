/*
{
  "責務": {
    "ikki_sennichite_test": "一揆千日の先後の目的切替、先手に千日手の加点がないこと、後手の千日手優先と反則の罰、サイクルの5分類、Core の千日手判定を使う着手決定を検証する"
  },
  "補足": [
    "期待値は盤面と式から手で求めた値を使う（例: 反則の効用は -(w_loss + 罰) = -11）",
    "失敗は標準エラーに出し、終了コードは失敗件数に従う"
  ]
}
*/

#include "kadoka/ikki/ikki_core.hpp"
#include "kadoka/ikki/ikki_policy.hpp"
#include "kadoka/position.hpp"
#include "kadoka/usi.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace kadoka::ikki;
namespace shogi = kadoka::shogi;

int g_failures = 0;

// {
//   責務: [expect: 条件が偽なら失敗件数を増やし、説明を標準エラーに出す],
//   処理: [1: 条件が偽なら失敗件数を1増やす 2: 説明を出す]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

// {
//   責務: [near: 2つの実数が誤差 1e-9 以内で等しいかを返す],
//   処理: [1: 差の絶対値が 1e-9 以下なら true を返す]
// }
bool near(double lhs, double rhs) {
    return std::fabs(lhs - rhs) <= 1e-9;
}

// {
//   責務: [candidate: 千日手の状態と確率を指定した候補を作る],
//   処理: [1: 手の名前・状態・確率を入れて返す]
// }
IkkiCandidate candidate(const char* move, RepetitionOutcome repetition, double win, double loss) {
    IkkiCandidate result;
    result.move = move;
    result.repetition = repetition;
    result.win = win;
    result.loss = loss;
    return result;
}

// {
//   責務: [test_router: 先後の別から目的が決まり、先後の切替が局面の途中で変わらないことを確かめる],
//   処理: [1: 先手は WinSeeking、後手は RepetitionSeeking になることを確かめる]
// }
void test_router() {
    expect(objective_for_side(true) == Objective::WinSeeking, "sente must seek win");
    expect(objective_for_side(false) == Objective::RepetitionSeeking, "gote must seek repetition");
}

// {
//   責務: [test_sente_no_draw_bonus: 先手は千日手に加点しない（千日手0 < 勝ち0.1 なので勝ちを選ぶ）],
//   処理: [1: 千日手と小さな勝ちの候補を先手の目的で比べる 2: 両方の SennichiteMode で勝ちの候補を選ぶことを確かめる]
// }
void test_sente_no_draw_bonus() {
    const std::vector<IkkiCandidate> candidates{
        candidate("5i5h", RepetitionOutcome::Draw, 0.0, 0.0),
        candidate("7g7f", RepetitionOutcome::None, 0.1, 0.0),
    };
    const IkkiConfig config{};
    for (const SennichiteMode mode : {SennichiteMode::Strict, SennichiteMode::Practical}) {
        const IkkiChoice choice = choose_ikki_move(Objective::WinSeeking, mode, candidates, config);
        expect(choice.index.has_value() && *choice.index == 1, "sente must not be drawn by repetition bonus");
    }
    expect(near(sente_utility(candidates[0], config), 0.0), "sente draw utility must be zero");
}

// {
//   責務: [test_gote_strict_prefers_draw: 後手の Strict は、勝ちが明白でも千日手を選ぶ],
//   処理: [1: 千日手と P(win)=0.9 の候補を Strict で比べ、千日手を選ぶことを確かめる]
// }
void test_gote_strict_prefers_draw() {
    const std::vector<IkkiCandidate> candidates{
        candidate("1a1b", RepetitionOutcome::None, 0.9, 0.0),
        candidate("5b5a", RepetitionOutcome::Draw, 0.0, 0.0),
    };
    const IkkiChoice choice =
        choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Strict, candidates, IkkiConfig{});
    expect(choice.index.has_value() && *choice.index == 1, "strict gote must prefer draw over clear win");
}

// {
//   責務: [test_gote_practical_clear_win: 後手の Practical は、勝ちが明白なら勝ちを選び、そうでなければ千日手を選ぶ],
//   処理: [1: P(win)=0.9 の候補を先に選ぶ 2: P(win)=0.5 では千日手を選ぶ]
// }
void test_gote_practical_clear_win() {
    const IkkiConfig config{};
    const std::vector<IkkiCandidate> clear{
        candidate("1a1b", RepetitionOutcome::None, 0.9, 0.0),
        candidate("5b5a", RepetitionOutcome::Draw, 0.0, 0.0),
    };
    const IkkiChoice clear_choice =
        choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Practical, clear, config);
    expect(clear_choice.index.has_value() && *clear_choice.index == 0, "practical gote must win when clear");

    const std::vector<IkkiCandidate> unclear{
        candidate("1a1b", RepetitionOutcome::None, 0.5, 0.0),
        candidate("5b5a", RepetitionOutcome::Draw, 0.0, 0.0),
    };
    const IkkiChoice unclear_choice =
        choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Practical, unclear, config);
    expect(unclear_choice.index.has_value() && *unclear_choice.index == 1, "practical gote must draw when not clear");
}

// {
//   責務: [test_perpetual_penalty: 連続王手の反則は引き分けではなく負けとして罰し、他の手より悪く扱う],
//   処理: [1: 反則の効用が -(w_loss + 罰) になることを確かめる 2: 通常の負けの手を選ぶことを確かめる]
// }
void test_perpetual_penalty() {
    const IkkiConfig config{};
    const IkkiCandidate perpetual = candidate("5i5h", RepetitionOutcome::MoverLoses, 0.0, 0.0);
    expect(near(gote_utility(perpetual, config), -11.0), "perpetual check must be penalized as a loss");
    const std::vector<IkkiCandidate> candidates{
        perpetual,
        candidate("1a1b", RepetitionOutcome::None, 0.0, 1.0),
    };
    const IkkiChoice choice =
        choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Strict, candidates, config);
    expect(choice.index.has_value() && *choice.index == 1, "perpetual check must not be chosen");
    expect(near(sente_utility(perpetual, config), -1.0), "sente perpetual check must be a loss");
}

// {
//   責務: [test_empty_and_tie: 候補が空なら選ばず、同点なら先に並んだ候補を選ぶ],
//   処理: [1: 空の候補で index が empty になることを確かめる 2: 同じ効用の2候補で先頭を選ぶことを確かめる]
// }
void test_empty_and_tie() {
    const IkkiChoice empty = choose_ikki_move(Objective::WinSeeking, SennichiteMode::Strict, {}, IkkiConfig{});
    expect(!empty.index.has_value(), "empty candidates must not choose");
    const std::vector<IkkiCandidate> tie{
        candidate("1a1b", RepetitionOutcome::None, 0.5, 0.5),
        candidate("9a9b", RepetitionOutcome::None, 0.5, 0.5),
    };
    const IkkiChoice choice = choose_ikki_move(Objective::WinSeeking, SennichiteMode::Strict, tie, IkkiConfig{});
    expect(choice.index.has_value() && *choice.index == 0, "tie must choose the first candidate");
}

// {
//   責務: [test_config_validation: 範囲外の設定を拒否し、Strict で w_draw <= w_win を拒否する],
//   処理: [1: 重みが1を超える設定で例外になることを確かめる 2: Strict で w_draw <= w_win なら例外、Practical では例外にならないことを確かめる]
// }
void test_config_validation() {
    IkkiConfig out_of_range{};
    out_of_range.w_draw = 1.5;
    bool threw = false;
    try {
        validate_config(out_of_range);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "out of range weight must be rejected");

    IkkiConfig equal{};
    equal.w_win = equal.w_draw;
    const std::vector<IkkiCandidate> candidates{candidate("1a1b", RepetitionOutcome::None, 0.5, 0.5)};
    threw = false;
    try {
        static_cast<void>(choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Strict, candidates, equal));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "strict must require w_draw > w_win");
    threw = false;
    try {
        static_cast<void>(choose_ikki_move(Objective::RepetitionSeeking, SennichiteMode::Practical, candidates, equal));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(!threw, "practical must not require w_draw > w_win");
}

// {
//   責務: [test_cycle_classification: サイクルを5種に分類し、反則を最優先で扱うことを確かめる],
//   処理: [1: 反則・脱出後の負け・千日手の確率の組ごとに分類を確かめる 2: 質の値に反則の罰が入ることを確かめる]
// }
void test_cycle_classification() {
    const IkkiConfig config{};
    expect(classify_cycle({true, 1.0, 0.0}, config) == CycleQuality::IllegalPerpetualCheck, "illegal must be first");
    expect(classify_cycle({false, 0.9, 0.6}, config) == CycleQuality::LosingCycle, "escape loss must be losing");
    expect(classify_cycle({false, 0.95, 0.0}, config) == CycleQuality::Forced, "high draw must be forced");
    expect(classify_cycle({false, 0.7, 0.0}, config) == CycleQuality::Stable, "middle draw must be stable");
    expect(classify_cycle({false, 0.3, 0.0}, config) == CycleQuality::Fragile, "low draw must be fragile");
    expect(near(cycle_quality_value({false, 0.9, 0.2}, config), 0.7), "cycle value must be draw minus escape loss");
    expect(near(cycle_quality_value({true, 0.9, 0.2}, config), -9.3), "cycle value must include the penalty");
}

// {
//   責務: [test_map_repetition: Core の千日手判定を手番側の視点に変える],
//   処理: [1: 連続王手で負けた側が手番側なら MoverLoses、相手なら MoverWins になることを確かめる]
// }
void test_map_repetition() {
    expect(map_repetition(shogi::RepetitionStatus::Draw, shogi::Color::Black) == RepetitionOutcome::Draw,
           "draw must map to draw");
    expect(map_repetition(shogi::RepetitionStatus::BlackLosesPerpetualCheck, shogi::Color::Black) ==
               RepetitionOutcome::MoverLoses,
           "black checker losing must be mover loss for black");
    expect(map_repetition(shogi::RepetitionStatus::BlackLosesPerpetualCheck, shogi::Color::White) ==
               RepetitionOutcome::MoverWins,
           "black checker losing must be mover win for white");
}

// {
//   責務: [test_core_decision: Core の履歴から、後手の4回目の出現を千日手として選び、Practical では明白な勝ちを選ぶことを確かめる],
//   処理: [
//     "1: 玉の往復 12 手で後手番の局面を作る",
//     "2: Strict の着手決定が 5b5a（千日手）を選び、trace に Draw が残ることを確かめる",
//     "3: Practical の着手決定は千日手以外（P(win)=0.9）を選ぶことを確かめる",
//     "4: 履歴が空なら例外になることを確かめる"
//   ]
// }
void test_core_decision() {
    std::vector<shogi::Position> history{shogi::Position::startpos()};
    const std::vector<std::string> cycle{"5i5h", "5a5b", "5h5i", "5b5a"};
    for (int round = 0; round < 3; ++round) {
        for (const std::string& text : cycle) {
            const auto move = shogi::move_from_usi(history.back(), text);
            expect(move.has_value(), "fixture move must be legal: " + text);
            history.push_back(history.back().after_move(*move));
        }
    }
    // 最後の1手（4回目の出現）を外すと、後手番の局面（5b に玉）が最後になる
    history.pop_back();
    expect(history.back().side_to_move() == shogi::Color::White, "fixture must end with gote to move");

    IkkiDecisionRequest request;
    request.version = "ikki-test";
    request.estimate = [](const shogi::Position&, shogi::Color) { return WinLossEstimate{0.9, 0.1}; };

    request.mode = SennichiteMode::Strict;
    const IkkiDecision strict = decide_fixed(history, request);
    expect(strict.stop_reason == IkkiStopReason::Completed, "strict decision must complete");
    expect(strict.objective == Objective::RepetitionSeeking, "gote decision must seek repetition");
    expect(strict.move.has_value() && shogi::move_to_usi(*strict.move) == "5b5a", "strict gote must repeat");
    bool draw_in_trace = false;
    for (const IkkiTraceEntry& entry : strict.trace) {
        if (entry.move == "5b5a") {
            draw_in_trace = entry.repetition == RepetitionOutcome::Draw;
        }
    }
    expect(draw_in_trace, "trace must record the draw for 5b5a");

    request.mode = SennichiteMode::Practical;
    const IkkiDecision practical = decide_fixed(history, request);
    expect(practical.move.has_value() && shogi::move_to_usi(*practical.move) != "5b5a",
           "practical gote must prefer a clear win over the draw");

    bool threw = false;
    try {
        static_cast<void>(decide_fixed({}, request));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty history must be rejected");
}

} // namespace

int main() {
    test_router();
    test_sente_no_draw_bonus();
    test_gote_strict_prefers_draw();
    test_gote_practical_clear_win();
    test_perpetual_penalty();
    test_empty_and_tie();
    test_config_validation();
    test_cycle_classification();
    test_map_repetition();
    test_core_decision();
    if (g_failures != 0) {
        std::cerr << g_failures << " ikki test(s) failed\n";
        return 1;
    }
    std::cout << "ikki_sennichite_test passed\n";
    return 0;
}
