#include "kadoka/option_policy/option_policy.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::option_policy::OptionIndex;
using kadoka::option_policy::OptionRunner;
using kadoka::option_policy::OptionSpec;

/* {
  "責務": {"require": "Releaseでも回帰条件を評価し、失敗理由を報告する"},
  "処理": ["1: 条件が偽なら例外を送出する"],
  "引数": {"condition": "期待条件", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"std::runtime_error": "期待条件が偽のとき"}
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {"expect_throw": "指定した処理が std::exception の派生を投げることを確かめる"},
  "処理": ["1: 処理を実行する", "2: 例外が出なければ失敗とする"],
  "引数": {"action": "確かめる処理", "message": "失敗理由"},
  "戻り値": {},
  "エラー": {"std::runtime_error": "例外が出なかったとき"}
} */
template <typename Action> void expect_throw(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {
  "責務": {"test_options_switch_after_max_steps": "option が上限手数で終わり、次の option に切り替わることを検証する"},
  "処理": ["1: 上限2と3の option を作る", "2: 1つ目を2手で終わらせ、切り替わりを確かめる", "3: 2つ目は3手で終わることを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "切り替わりが仕様と違うとき"}
} */
void test_options_switch_after_max_steps() {
    OptionRunner runner({OptionSpec{"first", 2}, OptionSpec{"second", 3}}, 1.0, 1.0);
    require(runner.ensure_active() == 0, "最初は未使用の添字0を選ぶ");
    require(runner.ensure_active() == 0, "実行中は同じ option を返す");
    runner.observe(0.0);
    require(runner.active() == OptionIndex{0}, "上限2の1手目では終わらない");
    runner.observe(0.0);
    require(!runner.active().has_value(), "上限2の2手目で終わる");
    require(runner.ensure_active() == 1, "終わった後は未使用の添字1へ切り替わる");
    runner.observe(0.0);
    runner.observe(0.0);
    require(runner.active() == OptionIndex{1}, "上限3の2手目では終わらない");
    runner.observe(0.0);
    require(!runner.active().has_value(), "上限3の3手目で終わる");
}

/* {
  "責務": {"test_discounted_return_and_incremental_mean": "割引収益が正しく計算され、平均が増分で更新されることを検証する"},
  "処理": ["1: 割引率0.5で報酬1を3手分与える", "2: 収益が1.75になることを確かめる", "3: 2回目の区間で平均が正しく更新されることを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "収益か平均が仕様と違うとき"}
} */
void test_discounted_return_and_incremental_mean() {
    OptionRunner runner({OptionSpec{"only", 3}}, 0.5, 0.0);
    static_cast<void>(runner.ensure_active());
    runner.observe(1.0);
    runner.observe(1.0);
    runner.observe(1.0);
    require(runner.stats()[0].count == 1, "1回目の区間を1回として数える");
    require(std::abs(runner.stats()[0].mean_return - 1.75) < 1e-12, "割引収益は 1 + 0.5 + 0.25 になる");

    static_cast<void>(runner.ensure_active());
    runner.observe(0.0);
    runner.observe(0.0);
    runner.observe(0.0);
    require(runner.stats()[0].count == 2, "2回目の区間を数える");
    require(std::abs(runner.stats()[0].mean_return - 0.875) < 1e-12, "平均は (1.75 + 0) / 2 になる");
}

/* {
  "責務": {"test_interrupt_keeps_partial_return": "途中終了は途中までの収益で統計を更新し、手数0の区間は数えないことを検証する"},
  "処理": ["1: 手数0の区間を途中終了しても統計が増えないことを確かめる", "2: 1手進めて途中終了し、その収益で統計を更新する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "途中終了の扱いが仕様と違うとき"}
} */
void test_interrupt_keeps_partial_return() {
    OptionRunner runner({OptionSpec{"a", 5}}, 1.0, 0.0);
    static_cast<void>(runner.ensure_active());
    runner.interrupt();
    require(runner.stats()[0].count == 0, "手数0の区間は統計に入れない");
    require(!runner.active().has_value(), "途中終了で実行中ではなくなる");

    static_cast<void>(runner.ensure_active());
    runner.observe(2.0);
    runner.interrupt();
    require(runner.stats()[0].count == 1, "1手進めた区間は数える");
    require(std::abs(runner.stats()[0].mean_return - 2.0) < 1e-12, "途中までの収益で平均を更新する");
    runner.interrupt();
    require(runner.stats()[0].count == 1, "実行中でない時の途中終了は何もしない");
}

/* {
  "責務": {"test_learns_better_option_from_outcomes": "報酬の高い option を経験から多く選ぶことを検証する"},
  "処理": ["1: 報酬0の option と報酬1の option を作る", "2: 200回の1手区間を回す", "3: 報酬1の option の選択が過半数で、平均収益が1に近いことを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "学習結果が仕様と違うとき"}
} */
void test_learns_better_option_from_outcomes() {
    OptionRunner runner({OptionSpec{"quiet", 1}, OptionSpec{"rewarding", 1}}, 1.0, 0.5);
    for (int episode = 0; episode < 200; ++episode) {
        const OptionIndex chosen = runner.ensure_active();
        runner.observe(chosen == 1 ? 1.0 : 0.0);
    }
    const auto& stats = runner.stats();
    require(stats[1].count > stats[0].count, "報酬の高い option を多く選ぶ");
    require(std::abs(stats[1].mean_return - 1.0) < 1e-12, "報酬の高い option の平均は1");
    require(std::abs(stats[0].mean_return) < 1e-12, "報酬の低い option の平均は0");
}

/* {
  "責務": {"test_probe_uses_given_labels": "probe の表示名は呼び出し側の値をそのまま使い、固定の名前を持たないことを検証する"},
  "処理": ["1: 任意の表示名で作る", "2: probe の行に同じ表示名と統計が入ることを確かめる"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "表示名や統計が一致しないとき"}
} */
void test_probe_uses_given_labels() {
    OptionRunner runner({OptionSpec{"陣形形成", 1}, OptionSpec{"custom-skill-7", 1}}, 1.0, 0.0);
    static_cast<void>(runner.ensure_active());
    runner.observe(0.5);
    const auto rows = runner.probe();
    require(rows.size() == 2, "probe は option の数だけ行を返す");
    require(rows[0].label == "陣形形成", "表示名は呼び出し側の値を使う");
    require(rows[1].label == "custom-skill-7", "2つ目の表示名も呼び出し側の値を使う");
    require(rows[0].count == 1 && std::abs(rows[0].mean_return - 0.5) < 1e-12, "統計が probe に入る");
    require(rows[1].count == 0, "未使用の option は0回");
}

/* {
  "責務": {"test_invalid_inputs_are_rejected": "不正な構成と不正な操作を例外で拒否することを検証する"},
  "処理": ["1: 空の option、上限0、範囲外の割引率と探索係数を拒否する", "2: 実行中でない observe と非有限の報酬を拒否する"],
  "引数": {},
  "戻り値": {},
  "エラー": {"std::runtime_error": "拒否すべき入力が通ったとき"}
} */
void test_invalid_inputs_are_rejected() {
    expect_throw([] { OptionRunner({}, 1.0, 0.0); }, "空の option を拒否する");
    expect_throw([] { OptionRunner({OptionSpec{"z", 0}}, 1.0, 0.0); }, "上限0を拒否する");
    expect_throw([] { OptionRunner({OptionSpec{"z", 1}}, 1.5, 0.0); }, "割引率の範囲外を拒否する");
    expect_throw([] { OptionRunner({OptionSpec{"z", 1}}, 1.0, -0.1); }, "負の探索係数を拒否する");
    expect_throw(
        [] {
            OptionRunner runner({OptionSpec{"z", 1}}, 1.0, 0.0);
            runner.observe(0.0);
        },
        "実行中でない observe を拒否する");
    expect_throw(
        [] {
            OptionRunner runner({OptionSpec{"z", 1}}, 1.0, 0.0);
            static_cast<void>(runner.ensure_active());
            runner.observe(std::nan(""));
        },
        "非有限の報酬を拒否する");
}

} /* namespace */

int main() {
    try {
        test_options_switch_after_max_steps();
        test_discounted_return_and_incremental_mean();
        test_interrupt_keeps_partial_return();
        test_learns_better_option_from_outcomes();
        test_probe_uses_given_labels();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "option_policy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "option_policy_test passed\n";
    return 0;
}
