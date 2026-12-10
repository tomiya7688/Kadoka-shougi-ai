#include "kadoka/blame/blame_assignment.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::blame::assign_blame;
using kadoka::blame::BlameConfig;
using kadoka::blame::BlameResult;
using kadoka::blame::CollapseEvent;
using kadoka::blame::MoveRecord;

// {
//   責務: [expect: 条件が偽なら失敗として終了する],
//   処理: [1: 条件を確認する] [2: 偽なら標準エラーへ出して終了する],
//   引数: [condition: 確認する条件] [message: 失敗時の説明],
//   戻り値: []
// }
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

// {
//   責務: [near: 二つの実数がほぼ等しいか確認する],
//   処理: [1: 差の絶対値が許容誤差以下か比べる],
//   引数: [a: 比較する値] [b: 比較する値] [tolerance: 許容誤差],
//   戻り値: [一致とみなせるならtrue]
// }
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

// {
//   責務: [expect_invalid: 関数が invalid_argument を投げることを確認する],
//   処理: [1: 関数を呼ぶ] [2: invalid_argument なら成功、他は失敗として扱う],
//   引数: [action: 呼び出す処理] [message: 失敗時の説明],
//   戻り値: []
// }
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    expect(false, message);
}

// {
//   責務: [test_single_event_total_equals_severity: 1つの崩壊の責任の合計がその深刻度と一致することを検証する],
//   処理: [1: 直前の手に最大の重みが付くことを確認する] [2: 合計が深刻度と一致することを確認する],
//   引数: [],
//   戻り値: []
// }
void test_single_event_total_equals_severity() {
    const std::vector<MoveRecord> moves = {{0, "a"}, {1, "b"}, {2, "c"}};
    const std::vector<CollapseEvent> events = {{3, 0.8}};
    const BlameConfig config{3, 0.5};

    const BlameResult result = assign_blame(moves, events, config);
    expect(result.unattributed_events == 0, "event with candidates must not be unattributed");
    expect(result.shares.size() == 3, "all three moves in the window must receive blame");

    double total = 0.0;
    for (const auto& share : result.shares)
        total += share.blame;
    expect(near(total, 0.8), "total blame must equal severity");

    // 重みは 1, 0.5, 0.25 の割合で、直前の手が最も大きい
    expect(result.shares[0].move_id == "a" && result.shares[2].move_id == "c", "moves must be ordered by ply");
    expect(near(result.shares[2].blame, 0.8 * 1.0 / 1.75), "latest move must get the largest weight");
    expect(near(result.shares[1].blame, 0.8 * 0.5 / 1.75), "earlier move must be weighted by discount");
    expect(near(result.shares[0].blame, 0.8 * 0.25 / 1.75), "oldest move must get the smallest weight");
}

// {
//   責務: [test_horizon_limits_window: 遡る範囲の外の手には責任を配らないことを検証する],
//   処理: [1: horizon の外の手が含まれないことを確認する] [2: 範囲内の手だけに配られることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_horizon_limits_window() {
    const std::vector<MoveRecord> moves = {{0, "far"}, {1, "near"}, {2, "last"}};
    const std::vector<CollapseEvent> events = {{3, 1.0}};
    const BlameResult result = assign_blame(moves, events, BlameConfig{1, 0.5});

    expect(result.shares.size() == 1, "horizon 1 must reach only the move right before the collapse");
    expect(result.shares[0].move_id == "last", "the only attributed move must be the one right before the collapse");
    expect(near(result.shares[0].blame, 1.0), "single candidate must receive the full severity");
}

// {
//   責務: [test_far_candidates_do_not_underflow: 遠い候補の重みが0に潰れても有限な責任になることを検証する],
//   処理: [1: 直前の手がない崩壊で、遠い手だけが候補の場合を作る] [2: 責任が有限で合計が深刻度と一致することを確認する],
//   引数: [],
//   戻り値: []
// }
void test_far_candidates_do_not_underflow() {
    const std::vector<MoveRecord> moves = {{0, "far"}};
    const BlameResult result = assign_blame(moves, std::vector<CollapseEvent>{{2000, 0.7}}, BlameConfig{2000, 0.5});
    expect(result.shares.size() == 1, "the far move must be attributed");
    expect(std::isfinite(result.shares[0].blame) && near(result.shares[0].blame, 0.7),
           "blame must be finite and equal the severity");
}

// {
//   責務: [test_unattributed_event_is_counted: 遡る手がない崩壊は配らず件数に数えることを検証する],
//   処理: [1: 手が無い場合に未配分になることを確認する] [2: 崩壊が手より前にしか無い場合も未配分になることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_unattributed_event_is_counted() {
    const BlameResult no_moves = assign_blame({}, std::vector<CollapseEvent>{{2, 0.5}}, BlameConfig{});
    expect(no_moves.shares.empty() && no_moves.unattributed_events == 1, "event without moves must be unattributed");

    const std::vector<MoveRecord> moves = {{5, "later"}};
    const BlameResult before = assign_blame(moves, std::vector<CollapseEvent>{{2, 0.5}}, BlameConfig{});
    expect(before.shares.empty() && before.unattributed_events == 1, "event before every move must be unattributed");
}

// {
//   責務: [test_blame_accumulates_across_events: 複数の崩壊の責任が同じ手に合算されることを検証する],
//   処理: [1: 二つの崩壊が同じ手に責任を配ることを確認する] [2: 合算結果が個別の和と一致することを確認する],
//   引数: [],
//   戻り値: []
// }
void test_blame_accumulates_across_events() {
    const std::vector<MoveRecord> moves = {{0, "a"}, {1, "b"}};
    const std::vector<CollapseEvent> events = {{2, 0.4}, {2, 0.6}};
    const BlameResult result = assign_blame(moves, events, BlameConfig{2, 0.5});

    expect(result.shares.size() == 2, "both moves must be present");
    double total = 0.0;
    for (const auto& share : result.shares)
        total += share.blame;
    expect(near(total, 1.0), "accumulated total must equal the sum of severities");
}

// {
//   責務: [test_zero_severity_is_skipped: 深刻度0の崩壊が責任を生まないことを検証する],
//   処理: [1: 深刻度0で手に責任が付かないことを確認する] [2: 未配分にはしないことを確認する],
//   引数: [],
//   戻り値: []
// }
void test_zero_severity_is_skipped() {
    const std::vector<MoveRecord> moves = {{0, "a"}, {1, "b"}};
    const BlameResult result = assign_blame(moves, std::vector<CollapseEvent>{{2, 0.0}}, BlameConfig{});
    expect(result.shares.empty(), "zero severity must not produce blame");
    expect(result.unattributed_events == 0, "zero severity event with candidates must not be unattributed");
}

// {
//   責務: [test_invalid_input_is_rejected: 不正な設定と入力を拒否することを検証する],
//   処理: [1: 設定の範囲外を拒否する] [2: 手数の増加違反・空の識別子を拒否する] [3: 深刻度の範囲外・非有限を拒否する],
//   引数: [],
//   戻り値: []
// }
void test_invalid_input_is_rejected() {
    const std::vector<MoveRecord> moves = {{0, "a"}};
    const std::vector<CollapseEvent> events = {{1, 0.5}};

    expect_invalid([&] { assign_blame(moves, events, BlameConfig{0, 0.5}); }, "zero horizon");
    expect_invalid([&] { assign_blame(moves, events, BlameConfig{1, 0.0}); }, "zero discount");
    expect_invalid([&] { assign_blame(moves, events, BlameConfig{1, 1.5}); }, "discount above one");
    expect_invalid([&] { assign_blame(moves, events, BlameConfig{1, std::numeric_limits<double>::quiet_NaN()}); },
                   "NaN discount");

    const std::vector<MoveRecord> repeated = {{1, "a"}, {1, "b"}};
    expect_invalid([&] { assign_blame(repeated, events, BlameConfig{}); }, "non-increasing ply");

    const std::vector<MoveRecord> empty_id = {{0, ""}};
    expect_invalid([&] { assign_blame(empty_id, events, BlameConfig{}); }, "empty move id");

    expect_invalid([&] { assign_blame(moves, std::vector<CollapseEvent>{{1, 1.5}}, BlameConfig{}); },
                   "severity above one");
    expect_invalid([&] { assign_blame(moves, std::vector<CollapseEvent>{{1, -0.1}}, BlameConfig{}); },
                   "negative severity");
    expect_invalid(
        [&] {
            assign_blame(moves, std::vector<CollapseEvent>{{1, std::numeric_limits<double>::infinity()}},
                         BlameConfig{});
        },
        "infinite severity");
}

} // namespace

int main() {
    test_single_event_total_equals_severity();
    test_horizon_limits_window();
    test_far_candidates_do_not_underflow();
    test_unattributed_event_is_counted();
    test_blame_accumulates_across_events();
    test_zero_severity_is_skipped();
    test_invalid_input_is_rejected();
    std::cout << "kadoka_blame_test passed\n";
    return 0;
}
