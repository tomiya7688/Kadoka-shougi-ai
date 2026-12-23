#include "kadoka/ichiki_sennichite/ichiki_sennichite.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ichiki_sennichite::build_repetition_state;
using kadoka::ichiki_sennichite::classify_cycle;
using kadoka::ichiki_sennichite::cycle_quality_name;
using kadoka::ichiki_sennichite::cycle_quality_value;
using kadoka::ichiki_sennichite::CycleObservation;
using kadoka::ichiki_sennichite::CycleQuality;
using kadoka::ichiki_sennichite::draw_funnel_value;
using kadoka::ichiki_sennichite::DrawFunnelTerms;
using kadoka::ichiki_sennichite::GameOutcome;
using kadoka::ichiki_sennichite::gote_utility;
using kadoka::ichiki_sennichite::GoteDrawPolicy;
using kadoka::ichiki_sennichite::GoteProbabilities;
using kadoka::ichiki_sennichite::GoteTerms;
using kadoka::ichiki_sennichite::objective_for_side;
using kadoka::ichiki_sennichite::Side;
using kadoka::ichiki_sennichite::side_name;
using kadoka::ichiki_sennichite::SideObjective;
using kadoka::ichiki_sennichite::SplitMetrics;

constexpr double kEps = 1e-9;

/* {
  "責務": "[require: 条件が偽なら失敗メッセージ付きで例外を送出する（テストの検査）]",
  "処理": "[1: 条件が偽なら runtime_error を送出する]",
  "引数": "[condition: 検査する条件] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[条件が偽なら std::runtime_error]"
} */
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/* {
  "責務": "[require_near: 2つの実数が許容誤差内で一致することを検査する]",
  "処理": "[1: 差の絶対値が kEps 以下か調べる] [2: 超えていれば例外を送出する]",
  "引数": "[actual: 実際の値] [expected: 期待値] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[一致しなければ std::runtime_error]"
} */
void require_near(double actual, double expected, const std::string& message) {
    require(std::abs(actual - expected) <= kEps, message);
}

/* {
  "責務": "[require_throws_invalid: 関数が std::invalid_argument を送出することを検査する]",
  "処理": "[1: 関数を呼び、invalid_argument なら成功とする] [2: 送出しない、または別の例外なら失敗とする]",
  "引数": "[call: 呼び出す関数] [message: 失敗時のメッセージ]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待した例外が出なければ std::runtime_error]"
} */
template <typename Callable> void require_throws_invalid(Callable call, const std::string& message) {
    bool thrown = false;
    try {
        static_cast<void>(call());
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": "[test_sente_objective_has_no_draw_contamination: 先手は千日手の項を無効にし、評価に寄与させないことを検査する（#356 の 14）]",
  "処理": "[1: 先手の目的を両方の方針で求める] [2: repetition_enabled が偽で、千日手の重みが 0 であることを確かめる] [3: 効用が 0 になることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_sente_objective_has_no_draw_contamination() {
    for (const GoteDrawPolicy policy : {GoteDrawPolicy::Strict, GoteDrawPolicy::Practical}) {
        const SideObjective sente = objective_for_side(Side::Sente, policy);
        require(!sente.repetition_enabled, "先手で千日手の項が有効になっています");
        require_near(sente.w_draw, 0.0, "先手の千日手の重みが 0 ではありません");
        const double utility = gote_utility(sente, GoteProbabilities{0.4, 0.5, 0.1}, GoteTerms{0.3, 0.3, 0.1, 0.1});
        require_near(utility, 0.0, "先手の効用が千日手の項で汚れています");
    }
}

/* {
  "責務": "[test_gote_strict_prefers_draw_over_win: 後手 Strict は千日手の重みを勝ちより大きくすることを検査する（#356 の STRICT）]",
  "処理": "[1: Strict の後手の目的を求める] [2: w_draw が w_win より大きいか確かめる] [3: Practical は勝ちの重みが Strict より大きいか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_gote_strict_prefers_draw_over_win() {
    const SideObjective strict = objective_for_side(Side::Gote, GoteDrawPolicy::Strict);
    require(strict.repetition_enabled, "後手で千日手の項が無効になっています");
    require(strict.w_draw > strict.w_win, "Strict で w_draw が w_win より大きくありません");
    const SideObjective practical = objective_for_side(Side::Gote, GoteDrawPolicy::Practical);
    require(practical.repetition_enabled, "Practical で千日手の項が無効になっています");
    // Practical は千日手に対する勝ちの相対的な重みが Strict より大きい（勝ちが明確なら勝ちを選べる）
    require(practical.w_draw / practical.w_win < strict.w_draw / strict.w_win,
            "Practical の千日手と勝ちの比が Strict より小さくありません");
    require(practical.w_draw > practical.w_win, "Practical で千日手が勝ちより優先されていません");
}

/* {
  "責務": "[test_gote_utility_formula: 後手の効用が重み・確率・項の式どおりに求まることを検査する（#356 の 10）]",
  "処理": "[1: 既知の値で効用を求める] [2: 期待値（w_draw・p_draw + w_win・p_win - w_loss・p_loss + 項）と比べる] [3: 項の符号が正しいか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_gote_utility_formula() {
    const SideObjective objective{true, 1.0, 2.0, 0.5};
    const GoteProbabilities probabilities{0.2, 0.5, 0.1};
    const GoteTerms terms{0.1, 0.2, 0.3, 0.05};
    // 2.0*0.5 + 1.0*0.2 - 0.5*0.1 + 0.1 + 0.2 - 0.3 - 0.05 = 1.0 + 0.2 - 0.05 + 0.1 + 0.2 - 0.3 - 0.05
    const double expected = 1.0 + 0.2 - 0.05 + 0.1 + 0.2 - 0.3 - 0.05;
    require_near(gote_utility(objective, probabilities, terms), expected, "後手の効用の式が一致しません");

    // 千日手の確率が高いほど、Strict の効用が大きくなること
    const SideObjective strict = objective_for_side(Side::Gote, GoteDrawPolicy::Strict);
    const GoteTerms zero{};
    const double low = gote_utility(strict, GoteProbabilities{0.5, 0.1, 0.4}, zero);
    const double high = gote_utility(strict, GoteProbabilities{0.1, 0.8, 0.1}, zero);
    require(high > low, "千日手の確率が高い方の効用が大きくなっていません");
}

/* {
  "責務": "[test_gote_utility_rejects_invalid_input: 範囲外・和が1超・非有限・負の重みを拒否することを検査する]",
  "処理": "[1: 確率の範囲外を拒否する] [2: 確率の和が1を超えるものを拒否する] [3: 非有限の項と負の重みを拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_gote_utility_rejects_invalid_input() {
    const SideObjective objective = objective_for_side(Side::Gote, GoteDrawPolicy::Strict);
    const GoteTerms zero{};
    require_throws_invalid([&] { static_cast<void>(gote_utility(objective, GoteProbabilities{-0.1, 0.5, 0.5}, zero)); },
                           "負の確率を拒否していません");
    require_throws_invalid([&] { static_cast<void>(gote_utility(objective, GoteProbabilities{0.6, 0.6, 0.0}, zero)); },
                           "確率の和の超過を拒否していません");
    require_throws_invalid(
        [&] {
            static_cast<void>(gote_utility(objective, GoteProbabilities{0.1, 0.1, 0.1},
                                           GoteTerms{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0, 0.0}));
        },
        "NaN の項を拒否していません");
    require_throws_invalid(
        [&] {
            static_cast<void>(
                gote_utility(SideObjective{true, -1.0, 1.0, 1.0}, GoteProbabilities{0.1, 0.1, 0.1}, zero));
        },
        "負の重みを拒否していません");
}

/* {
  "責務": "[test_cycle_quality_value_formula: サイクル品質値が p_draw - p_loss - 反則の罰 の式どおりか検査する（#356 の 8）]",
  "処理": "[1: 反則なしの値を求める] [2: 反則ありの値は罰の分だけ小さいことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_cycle_quality_value_formula() {
    const CycleObservation normal{0.7, 0.2, true, false};
    require_near(cycle_quality_value(normal), 0.5, "品質値の式が一致しません");
    CycleObservation illegal = normal;
    illegal.perpetual_check_illegal = true;
    require(cycle_quality_value(illegal) < cycle_quality_value(normal), "反則の罰が効いていません");
}

/* {
  "責務": "[test_classify_cycle: サイクルの分類が順序どおりに決まることを検査する（#356 の 8）]",
  "処理": "[1: 反則は ILLEGAL_PERPETUAL_CHECK] [2: 負けやすい方は LOSING_CYCLE] [3: 逃げ手が無く千日手が強いと FORCED] [4: 品質が高いと STABLE、低いと FRAGILE]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_classify_cycle() {
    require(classify_cycle(CycleObservation{0.9, 0.0, true, true}) == CycleQuality::IllegalPerpetualCheck,
            "反則が分類されていません");
    require(classify_cycle(CycleObservation{0.2, 0.6, true, false}) == CycleQuality::LosingCycle,
            "LOSING_CYCLE が分類されていません");
    require(classify_cycle(CycleObservation{0.9, 0.0, false, false}) == CycleQuality::Forced,
            "FORCED が分類されていません");
    require(classify_cycle(CycleObservation{0.9, 0.1, true, false}) == CycleQuality::Stable,
            "STABLE が分類されていません");
    require(classify_cycle(CycleObservation{0.4, 0.1, true, false}) == CycleQuality::Fragile,
            "FRAGILE が分類されていません");
    require(cycle_quality_name(CycleQuality::LosingCycle) == "LOSING_CYCLE", "品質の機械名が一致しません");
}

/* {
  "責務": "[test_draw_funnel_value: 漏斗の値が式どおりか、範囲外を拒否するか検査する（#356 の 5）]",
  "処理": "[1: 既知の項で値を求める] [2: 範囲外の項を拒否する]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_draw_funnel_value() {
    const DrawFunnelTerms terms{0.8, 0.5, 0.4, 0.3, 0.2};
    require_near(draw_funnel_value(terms), 0.8 + 0.5 + 0.4 - 0.3 - 0.2, "漏斗の値の式が一致しません");
    require_throws_invalid([] { static_cast<void>(draw_funnel_value(DrawFunnelTerms{1.5, 0.0, 0.0, 0.0, 0.0})); },
                           "範囲外の漏斗の項を拒否していません");
}

/* {
  "責務": "[test_repetition_state: 履歴から出現回数と同一局面までの手数を求めることを検査する（#356 の 3）]",
  "処理": "[1: 空の履歴を拒否する] [2: 初出の局面は出現1回・手数0] [3: 同じ局面が繰り返す場合の回数と直前の距離を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_repetition_state() {
    require_throws_invalid([] { static_cast<void>(build_repetition_state(std::span<const std::uint64_t>{})); },
                           "空の履歴を拒否していません");
    const std::vector<std::uint64_t> fresh{1, 2, 3};
    const auto fresh_state = build_repetition_state(fresh);
    require(fresh_state.occurrence_count == 1 && fresh_state.cycle_length == 0, "初出の局面の出現状態が一致しません");
    // a b a c a: 末尾 a は3回出現し、直前の a は2手前
    const std::vector<std::uint64_t> cycle{10, 20, 10, 30, 10};
    const auto cycle_state = build_repetition_state(cycle);
    require(cycle_state.occurrence_count == 3, "出現回数が一致しません");
    require(cycle_state.cycle_length == 2, "直前の同一局面までの手数が一致しません");
}

/* {
  "責務": "[test_split_metrics: 先後別の勝率・千日手率・負け率を別々に数えることを検査する（#356 の 24）]",
  "処理": "[1: 局数0の率は値なしであることを確かめる] [2: 先後の結果を記録する] [3: 先手の勝ちは後手の負け、後手の千日手は先手の千日手率に入らないことを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_split_metrics() {
    SplitMetrics metrics;
    require(!metrics.win_rate(Side::Gote).has_value(), "局数0の勝率が値を持っています");
    require(!metrics.sennichite_rate(Side::Sente).has_value(), "局数0の千日手率が値を持っています");

    metrics.record(Side::Sente, GameOutcome::SenteWin);
    metrics.record(Side::Sente, GameOutcome::GoteWin);
    metrics.record(Side::Gote, GameOutcome::Sennichite);
    metrics.record(Side::Gote, GameOutcome::GoteWin);
    metrics.record(Side::Gote, GameOutcome::OtherDraw);

    require_near(*metrics.win_rate(Side::Sente), 0.5, "先手の勝率が一致しません");
    require_near(*metrics.loss_rate(Side::Sente), 0.5, "先手の負け率が一致しません");
    require(metrics.tally(Side::Sente).sennichite == 0, "先手に千日手が数えられています");
    require_near(*metrics.sennichite_rate(Side::Gote), 1.0 / 3.0, "後手の千日手率が一致しません");
    require_near(*metrics.win_rate(Side::Gote), 1.0 / 3.0, "後手の勝率が一致しません");
    require(metrics.tally(Side::Gote).other_draws == 1, "千日手以外の引き分けが数えられていません");
    require(metrics.tally(Side::Gote).games == 3, "後手の局数が一致しません");
}

/* {
  "責務": "[test_side_names: 手番と品質の機械名が固定の文字列であることを検査する]",
  "処理": "[1: 先手と後手の名前を確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[検査に失敗すれば std::runtime_error]"
} */
void test_side_names() {
    require(side_name(Side::Sente) == "Sente", "先手の名前が一致しません");
    require(side_name(Side::Gote) == "Gote", "後手の名前が一致しません");
}

/* {
  "責務": "[run_all: すべての検査を順に実行し、失敗した検査の名前を表示する]",
  "処理": "[1: 検査を順に呼ぶ] [2: 例外が出た検査の名前と内容を表示する]",
  "引数": "[なし]",
  "戻り値": "[failures: 失敗した検査の数]",
  "副作用": "[失敗を標準エラーへ表示する]",
  "エラー": "[例外は内部で捕捉し、数として返す]"
} */
int run_all() {
    struct Case {
        const char* name;
        void (*fn)();
    };
    const std::vector<Case> cases{
        {"sente_objective_has_no_draw_contamination", test_sente_objective_has_no_draw_contamination},
        {"gote_strict_prefers_draw_over_win", test_gote_strict_prefers_draw_over_win},
        {"gote_utility_formula", test_gote_utility_formula},
        {"gote_utility_rejects_invalid_input", test_gote_utility_rejects_invalid_input},
        {"cycle_quality_value_formula", test_cycle_quality_value_formula},
        {"classify_cycle", test_classify_cycle},
        {"draw_funnel_value", test_draw_funnel_value},
        {"repetition_state", test_repetition_state},
        {"split_metrics", test_split_metrics},
        {"side_names", test_side_names},
    };
    int failures = 0;
    for (const Case& c : cases) {
        try {
            c.fn();
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "失敗: " << c.name << ": " << error.what() << "\n";
        }
    }
    return failures;
}

} // namespace

/* {
  "責務": "[main: 一揆千日の純粋部分の検査を実行し、結果を終了コードで返す]",
  "処理": "[1: run_all で全検査を実行する] [2: 失敗が無ければ成功を表示する]",
  "引数": "[なし]",
  "戻り値": "[exit_code: 失敗が無ければ 0、あれば 1]",
  "副作用": "[結果を標準出力・標準エラーへ表示する]",
  "エラー": "[なし]"
} */
int main() {
    const int failures = run_all();
    if (failures != 0) {
        return 1;
    }
    std::cout << "ichiki_sennichite_test: すべて成功\n";
    return 0;
}
