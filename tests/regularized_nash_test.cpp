#include "kadoka/regularized_nash/regularized_nash.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::regularized_nash::action_values;
using kadoka::regularized_nash::best_response_value;
using kadoka::regularized_nash::expected_payoff;
using kadoka::regularized_nash::exploitability;
using kadoka::regularized_nash::exploitability_against;
using kadoka::regularized_nash::PayoffMatrix;
using kadoka::regularized_nash::regularized_nash_update;
using kadoka::regularized_nash::RegularizedNashOptions;
using kadoka::regularized_nash::run_self_play;

/* {
  "責務": "テストの条件が偽ならエラーとして記録する",
  "処理": ["条件が偽なら失敗の名前を標準エラーへ出し、失敗数を増やす"],
  "引数": {"condition": "検査する条件", "name": "失敗時に出す名前"},
  "戻り値": "条件が真ならtrue",
  "副作用": "失敗時に標準エラーへ出力し、failures を増やす"
} */
int failures = 0;
bool check(bool condition, const std::string& name) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << name << '\n';
    }
    return condition;
}

/* {
  "責務": "2つの浮動小数点数が許容誤差内で等しいかを検査する",
  "処理": ["差の絶対値が tolerance 以下ならtrueを返す"],
  "引数": {"actual": "実測値", "expected": "期待値", "tolerance": "許容誤差"},
  "戻り値": "等しいならtrue"
} */
bool near(double actual, double expected, double tolerance = 1e-9) {
    return std::fabs(actual - expected) <= tolerance;
}

/* {
  "責務": "例外が投げられることを確かめる",
  "処理": ["関数を実行し、std::invalid_argument が出たらtrueを返す"],
  "引数": {"action": "実行する処理"},
  "戻り値": "invalid_argument が投げられたならtrue"
} */
template <typename Action> bool throws_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": "じゃんけん（スカラー行列）の利得行列を作る",
  "処理": ["行が自分、列が相手の利得 -1, 0, 1 を並べる"],
  "戻り値": "じゃんけんの利得行列（対称・歪対称ゲーム）"
} */
PayoffMatrix rock_paper_scissors() {
    return PayoffMatrix::from_rows({{0.0, -1.0, 1.0}, {1.0, 0.0, -1.0}, {-1.0, 1.0, 0.0}});
}

/* {
  "責務": "利得行列の検証と行優先の並びを検査する",
  "処理": ["正しい行列の要素と大きさを確かめる", "空・長方形でない・非有限の入力を拒否する"],
  "戻り値": "なし（失敗は failures に記録する）"
} */
void test_payoff_matrix() {
    const PayoffMatrix matrix = PayoffMatrix::from_rows({{1.0, 2.0, 3.0}, {4.0, 5.0, 6.0}});
    check(matrix.rows == 2 && matrix.cols == 3, "行列の大きさ");
    check(near(matrix.at(1, 2), 6.0) && near(matrix.at(0, 1), 2.0), "行優先の並び");
    check(throws_invalid([] { (void)PayoffMatrix::from_rows({}); }), "空の利得行列を拒否する");
    check(throws_invalid([] { (void)PayoffMatrix::from_rows({{1.0, 2.0}, {3.0}}); }), "長方形でない利得行列を拒否する");
    check(throws_invalid([] { (void)PayoffMatrix::from_rows({{std::nan(""), 1.0}}); }), "非有限の利得を拒否する");
    check(throws_invalid([&matrix] { (void)matrix.at(2, 0); }), "範囲外の添字を拒否する");
}

/* {
  "責務": "行動価値と期待利得が手計算の値と一致するかを検査する",
  "処理": ["じゃんけんで相手が一様な時の行動価値は0になる", "相手が石を出す時の期待利得を確かめる", "不正な相手方策を拒否する"],
  "戻り値": "なし（失敗は failures に記録する）"
} */
void test_action_values_and_payoff() {
    const PayoffMatrix rps = rock_paper_scissors();
    const std::vector<double> uniform{1.0 / 3, 1.0 / 3, 1.0 / 3};
    const std::vector<double> values = action_values(rps, uniform);
    check(values.size() == 3 && near(values[0], 0.0) && near(values[1], 0.0) && near(values[2], 0.0),
          "一様な相手に対する行動価値は0");

    const std::vector<double> paper{0.0, 1.0, 0.0};
    const std::vector<double> rock{1.0, 0.0, 0.0};
    check(near(expected_payoff(rps, rock, paper), -1.0), "石は紙に負ける");
    check(near(expected_payoff(rps, paper, rock), 1.0), "紙は石に勝つ");
    check(throws_invalid([&rps] {
              const std::vector<double> bad{0.5, 0.2, 0.2};
              (void)action_values(rps, bad);
          }),
          "和が1でない相手方策を拒否する");
    check(throws_invalid([&rps] {
              const std::vector<double> short_policy{0.5, 0.5};
              (void)action_values(rps, short_policy);
          }),
          "長さの違う相手方策を拒否する");
}

/* {
  "責務": "搾取可能性と相手に対する搾取の値が手計算と一致するかを検査する",
  "処理": ["一様な方策の搾取可能性は0", "石だけの方策は最悪の相手に1だけ搾取される", "紙に対して石は最良応答の差2を持つ"],
  "戻り値": "なし（失敗は failures に記録する）"
} */
void test_exploitability() {
    const PayoffMatrix rps = rock_paper_scissors();
    const std::vector<double> uniform{1.0 / 3, 1.0 / 3, 1.0 / 3};
    const std::vector<double> rock{1.0, 0.0, 0.0};
    const std::vector<double> paper{0.0, 1.0, 0.0};
    check(near(exploitability(rps, uniform), 0.0), "一様方策の搾取可能性は0");
    check(near(exploitability(rps, rock), 1.0), "石だけの方策は搾取可能性1");
    check(near(best_response_value(rps, paper), 1.0), "紙に対する最良応答は1（鋏）");
    check(near(exploitability_against(rps, rock, paper), 2.0), "紙に対して石は差2");
    check(near(exploitability_against(rps, uniform, paper), 1.0), "紙に対して一様方策は最良応答との差1");
    check(near(exploitability_against(rps, paper, paper), 1.0), "紙に対して紙は鋏との差1");
    check(near(exploitability_against(rps, rock, rock), 1.0), "石に対して石は紙との差1");
    check(near(exploitability(rps, rock, 0.5), 1.5), "ゲームの価値を基準にできる");
    check(throws_invalid([&rps] {
              const std::vector<double> bad{0.5, 0.5};
              (void)exploitability(rps, bad);
          }),
          "長さの違う方策を拒否する");
}

/* {
  "責務": "正則化Nash更新の閉形式との一致と、極端な正則化での振る舞いを検査する",
  "処理": [
    "正則化0の更新は行動価値の指数で重みづけされる",
    "正則化が強い時は参照方策と現在方策の幾何平均になる",
    "τ=1 の時は参照方策そのものになる",
    "不正な学習率・正則化を拒否する"
  ],
  "戻り値": "なし（失敗は failures に記録する）"
} */
void test_update_formula() {
    const std::vector<double> current{0.5, 0.5};
    const std::vector<double> uniform{0.5, 0.5};
    const std::vector<double> values{1.0, 0.0};
    const std::vector<double> plain = regularized_nash_update(current, uniform, values, 1.0, 0.0);
    const double e = std::exp(1.0);
    check(near(plain[0], e / (e + 1.0)) && near(plain[1], 1.0 / (e + 1.0)), "正則化0は指数の重みづけ");

    // τ = 0.5 のとき x' ∝ sqrt(x * ref) になる。
    const std::vector<double> reference{0.9, 0.1};
    const std::vector<double> zero_values{0.0, 0.0};
    const std::vector<double> mixed = regularized_nash_update(current, reference, zero_values, 0.5, 1.0);
    check(near(mixed[0], 0.75, 1e-12) && near(mixed[1], 0.25, 1e-12), "幾何平均による引き寄せ");

    const std::vector<double> pinned = regularized_nash_update(current, reference, zero_values, 1.0, 1.0);
    check(near(pinned[0], 0.9, 1e-12) && near(pinned[1], 0.1, 1e-12), "τ=1 かつ行動価値0なら参照方策そのもの");

    const std::vector<double> edge{1.0, 0.0};
    const std::vector<double> zero_mass = regularized_nash_update(edge, uniform, values, 0.5, 0.5);
    check(near(zero_mass[1], 0.0, 1e-12) && near(zero_mass[0], 1.0, 1e-12), "確率0の行動は戻らない");

    check(throws_invalid([&] { (void)regularized_nash_update(current, uniform, values, 0.0, 0.1); }),
          "学習率0を拒否する");
    check(throws_invalid([&] { (void)regularized_nash_update(current, uniform, values, 0.5, -0.1); }),
          "負の正則化を拒否する");
    check(throws_invalid([&] { (void)regularized_nash_update(current, uniform, values, 2.0, 1.0); }), "τ>1 を拒否する");
    const std::vector<double> zero_ref{0.0, 1.0};
    check(throws_invalid([&] { (void)regularized_nash_update(current, zero_ref, values, 0.1, 0.1); }),
          "0を含む参照方策を拒否する");
}

/* {
  "責務": "自己対戦の更新が、じゃんけんの一様なNash方策へ収束することを検査する",
  "処理": [
    "非一様な初期方策から反復すると、搾取可能性が初期より小さくなる",
    "収束時の方策は一様に近く、搾取可能性が小さい",
    "同じ入力からは同じ結果になる（決定的）",
    "不正なオプションを拒否する"
  ],
  "戻り値": "なし（失敗は failures に記録する）"
} */
void test_self_play_convergence() {
    const PayoffMatrix rps = rock_paper_scissors();
    const std::vector<double> reference{1.0 / 3, 1.0 / 3, 1.0 / 3};
    const std::vector<double> initial{0.6, 0.3, 0.1};

    RegularizedNashOptions options;
    options.step_size = 0.1;
    options.regularization = 0.5;
    options.max_iterations = 5000;
    options.tolerance = 1e-4;

    const auto result = run_self_play(rps, reference, initial, options);
    check(result.history.size() == result.iterations + 1, "履歴の長さは反復数+1");
    check(result.history.front() > result.history.back(), "搾取可能性が減る");
    check(result.converged, "じゃんけんは収束する");
    check(result.exploitability <= options.tolerance, "収束判定を満たす");
    check(near(result.policy[0], 1.0 / 3, 1e-2) && near(result.policy[2], 1.0 / 3, 1e-2), "一様方策へ近づく");

    const auto again = run_self_play(rps, reference, initial, options);
    check(again.policy == result.policy && again.iterations == result.iterations, "同じ入力は同じ結果");

    RegularizedNashOptions already = options;
    const std::vector<double> uniform{1.0 / 3, 1.0 / 3, 1.0 / 3};
    const auto immediate = run_self_play(rps, reference, uniform, already);
    check(immediate.converged && immediate.iterations == 0, "初期方策が収束済みなら反復しない");

    RegularizedNashOptions capped = options;
    capped.max_iterations = 2;
    const auto limited = run_self_play(rps, reference, initial, capped);
    check(limited.iterations == 2 && !limited.converged, "反復上限で止まる");

    RegularizedNashOptions bad = options;
    bad.step_size = 0.0;
    check(throws_invalid([&] { (void)run_self_play(rps, reference, initial, bad); }), "学習率0のオプションを拒否する");
    bad = options;
    bad.step_size = 1.0;
    bad.regularization = 2.0;
    check(throws_invalid([&] { (void)run_self_play(rps, reference, initial, bad); }),
          "step*regularization>1 を拒否する");
    bad = options;
    bad.tolerance = -1.0;
    check(throws_invalid([&] { (void)run_self_play(rps, reference, initial, bad); }), "負の収束判定を拒否する");
    const PayoffMatrix rect = PayoffMatrix::from_rows({{0.0, 1.0}});
    check(throws_invalid([&] { (void)run_self_play(rect, reference, initial, options); }), "正方でない行列を拒否する");
}

} // namespace

int main() {
    test_payoff_matrix();
    test_action_values_and_payoff();
    test_exploitability();
    test_update_formula();
    test_self_play_convergence();
    if (failures != 0) {
        std::cerr << "regularized_nash_test: " << failures << " 件失敗\n";
        return 1;
    }
    std::cout << "regularized_nash_test: OK\n";
    return 0;
}
