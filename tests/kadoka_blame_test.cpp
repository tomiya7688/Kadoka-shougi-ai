#include "kadoka/blame/blame_assignment.hpp"
#include "kadoka/blame/collapse_from_bad_move.hpp"
#include "kadoka/training/bad_move_label.hpp"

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

/*
{
  "責務": { "expect": "条件が偽なら失敗として終了する" },
  "処理": [
    "条件を確認する",
    "偽なら標準エラーへ出して終了する"
  ],
  "引数": {
    "condition": "確認する条件",
    "message": "失敗時の説明"
  },
  "戻り値": []
}
*/
void expect(const bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        std::exit(1);
    }
}

/*
{
  "責務": { "near": "二つの実数がほぼ等しいか確認する" },
  "処理": [
    "差の絶対値が許容誤差以下か比べる"
  ],
  "引数": {
    "a": "比較する値",
    "b": "比較する値",
    "tolerance": "許容誤差"
  },
  "戻り値": { "result": "一致とみなせるなら true" }
}
*/
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::fabs(a - b) <= tolerance;
}

/*
{
  "責務": { "expect_invalid": "関数が invalid_argument を投げることを確認する" },
  "処理": [
    "関数を呼ぶ",
    "invalid_argument なら成功、他は失敗として扱う"
  ],
  "引数": {
    "action": "呼び出す処理",
    "message": "失敗時の説明"
  },
  "戻り値": []
}
*/
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    expect(false, message);
}

/*
{
  "責務": { "test_single_event_total_equals_severity": "1つの崩壊の責任の合計がその深刻度と一致することを検証する" },
  "処理": [
    "直前の手に最大の重みが付くことを確認する",
    "合計が深刻度と一致することを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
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

    /* 重みは 1, 0.5, 0.25 の割合で、直前の手が最も大きい */
    expect(result.shares[0].move_id == "a" && result.shares[2].move_id == "c", "moves must be ordered by ply");
    expect(near(result.shares[2].blame, 0.8 * 1.0 / 1.75), "latest move must get the largest weight");
    expect(near(result.shares[1].blame, 0.8 * 0.5 / 1.75), "earlier move must be weighted by discount");
    expect(near(result.shares[0].blame, 0.8 * 0.25 / 1.75), "oldest move must get the smallest weight");
}

/*
{
  "責務": { "test_horizon_limits_window": "遡る範囲の外の手には責任を配らないことを検証する" },
  "処理": [
    "horizon の外の手が含まれないことを確認する",
    "範囲内の手だけに配られることを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_horizon_limits_window() {
    const std::vector<MoveRecord> moves = {{0, "far"}, {1, "near"}, {2, "last"}};
    const std::vector<CollapseEvent> events = {{3, 1.0}};
    const BlameResult result = assign_blame(moves, events, BlameConfig{1, 0.5});

    expect(result.shares.size() == 1, "horizon 1 must reach only the move right before the collapse");
    expect(result.shares[0].move_id == "last", "the only attributed move must be the one right before the collapse");
    expect(near(result.shares[0].blame, 1.0), "single candidate must receive the full severity");
}

/*
{
  "責務": { "test_far_candidates_do_not_underflow": "遠い候補の重みが0に潰れても有限な責任になることを検証する" },
  "処理": [
    "直前の手がない崩壊で、遠い手だけが候補の場合を作る",
    "責任が有限で合計が深刻度と一致することを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_far_candidates_do_not_underflow() {
    const std::vector<MoveRecord> moves = {{0, "far"}};
    const BlameResult result = assign_blame(moves, std::vector<CollapseEvent>{{2000, 0.7}}, BlameConfig{2000, 0.5});
    expect(result.shares.size() == 1, "the far move must be attributed");
    expect(std::isfinite(result.shares[0].blame) && near(result.shares[0].blame, 0.7),
           "blame must be finite and equal the severity");
}

/*
{
  "責務": { "test_unattributed_event_is_counted": "遡る手がない崩壊は配らず件数に数えることを検証する" },
  "処理": [
    "手が無い場合に未配分になることを確認する",
    "崩壊が手より前にしか無い場合も未配分になることを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_unattributed_event_is_counted() {
    const BlameResult no_moves = assign_blame({}, std::vector<CollapseEvent>{{2, 0.5}}, BlameConfig{});
    expect(no_moves.shares.empty() && no_moves.unattributed_events == 1, "event without moves must be unattributed");

    const std::vector<MoveRecord> moves = {{5, "later"}};
    const BlameResult before = assign_blame(moves, std::vector<CollapseEvent>{{2, 0.5}}, BlameConfig{});
    expect(before.shares.empty() && before.unattributed_events == 1, "event before every move must be unattributed");
}

/*
{
  "責務": { "test_blame_accumulates_across_events": "複数の崩壊の責任が同じ手に合算されることを検証する" },
  "処理": [
    "二つの崩壊が同じ手に責任を配ることを確認する",
    "合算結果が個別の和と一致することを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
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

/*
{
  "責務": { "test_zero_severity_is_skipped": "深刻度0の崩壊が責任を生まないことを検証する" },
  "処理": [
    "深刻度0で手に責任が付かないことを確認する",
    "未配分にはしないことを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_zero_severity_is_skipped() {
    const std::vector<MoveRecord> moves = {{0, "a"}, {1, "b"}};
    const BlameResult result = assign_blame(moves, std::vector<CollapseEvent>{{2, 0.0}}, BlameConfig{});
    expect(result.shares.empty(), "zero severity must not produce blame");
    expect(result.unattributed_events == 0, "zero severity event with candidates must not be unattributed");
}

/*
{
  "責務": { "test_invalid_input_is_rejected": "不正な設定と入力を拒否することを検証する" },
  "処理": [
    "設定の範囲外を拒否する",
    "手数の増加違反・空の識別子を拒否する",
    "深刻度の範囲外・非有限を拒否する"
  ],
  "引数": {},
  "戻り値": []
}
*/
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

/*
{
  "責務": { "test_label_to_collapse_event_keeps_ply_and_severity": "悪手ラベルから崩壊イベントへの変換で手数と深刻度がそのまま渡ることを検証する" },
  "処理": [
    "手数と深刻度と信頼度を持つラベルを作る",
    "変換した崩壊の手数と深刻度を確認する",
    "信頼度が深刻度に混ざらないことを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_label_to_collapse_event_keeps_ply_and_severity() {
    kadoka::shogi::training::BadMoveLabel label;
    label.game_id = "game-blame";
    label.ply = 7;
    label.reasons = {"eval_drop"};
    label.severity = 0.25;
    label.confidence = 0.9;

    const CollapseEvent event = kadoka::blame::to_collapse_event(label);
    expect(event.ply == 7, "converted ply should match the label ply");
    expect(near(event.severity, 0.25), "converted severity should be the label severity, not the confidence");
}

/*
{
  "責務": { "test_converted_labels_feed_blame": "変換した崩壊を assign_blame に渡すと深刻度の合計が配られることを検証する" },
  "処理": [
    "手の一覧と悪手ラベルを作る",
    "変換して assign_blame に渡す",
    "責任の合計が深刻度と一致することを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_converted_labels_feed_blame() {
    const std::vector<MoveRecord> moves{{4, "m4"}, {5, "m5"}, {6, "m6"}};

    kadoka::shogi::training::BadMoveLabel label;
    label.game_id = "game-blame";
    label.ply = 6;
    label.severity = 0.6;

    const std::vector<CollapseEvent> events{kadoka::blame::to_collapse_event(label)};
    const BlameResult result = assign_blame(moves, events, BlameConfig{});
    double total = 0.0;
    for (const auto& share : result.shares)
        total += share.blame;
    expect(near(total, 0.6, 1e-9), "converted label severity should be distributed in full");
    expect(result.unattributed_events == 0, "converted label with prior moves should be attributed");
}

/*
{
  "責務": { "test_converted_out_of_range_severity_is_rejected": "変換後の範囲外の深刻度が assign_blame で拒否されることを検証する" },
  "処理": [
    "深刻度1.5のラベルを変換する",
    "変換は成功し、assign_blame が invalid_argument を投げることを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_converted_out_of_range_severity_is_rejected() {
    const std::vector<MoveRecord> moves{{0, "m0"}, {1, "m1"}};

    kadoka::shogi::training::BadMoveLabel label;
    label.game_id = "game-blame";
    label.ply = 1;
    label.severity = 1.5;

    const std::vector<CollapseEvent> events{kadoka::blame::to_collapse_event(label)};
    expect_invalid([&] { assign_blame(moves, events, BlameConfig{}); }, "out of range converted severity");
}

/*
{
  "責務": { "test_generated_label_is_not_saturated_in_blame": "悪手ラベル生成器の深刻度が変換後も範囲内で責任の合計に配られることを検証する" },
  "処理": [
    "評価の急落が閾値の3倍の候補を生成する",
    "変換して assign_blame に渡す",
    "深刻度0.75が全額配られ、0ではない・1未満であることを確認する"
  ],
  "補足": [
    "急落 900 は閾値 300 の3倍で、比率 r = 3 となり深刻度は 0.75 になる"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_generated_label_is_not_saturated_in_blame() {
    using namespace kadoka::shogi::training;
    const std::vector<MoveRecord> moves{{4, "m4"}, {5, "m5"}, {6, "m6"}};

    BadMoveCandidateInput input;
    input.game_id = "game-generated";
    input.ply = 6;
    input.eval_before_cp = 1000.0;
    input.eval_after_cp = 100.0; /* 急落 900 = 閾値300の3倍。比率 r = 3 なので深刻度 0.75 */
    input.confidence = 0.4;

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    expect(labels.size() == 1, "generated candidate should produce one label");
    expect(labels[0].severity > 0.0 && labels[0].severity < 1.0, "generated severity should be strictly inside (0, 1)");
    expect(near(labels[0].severity, 0.75, 1e-12), "severity should be r / (1 + r) with r = 3");

    const std::vector<CollapseEvent> events{kadoka::blame::to_collapse_event(labels[0])};
    const BlameResult result = assign_blame(moves, events, BlameConfig{});
    double total = 0.0;
    for (const auto& share : result.shares)
        total += share.blame;
    expect(near(total, 0.75, 1e-9), "generated severity should be distributed in full");
}

/*
{
  "責務": { "test_no_candidate_label_gives_no_blame": "候補にならなかった局面（深刻度0の既定ラベル）が責任を生まないことを検証する" },
  "処理": [
    "候補にならない入力を判定し、ラベルが無いことを確認する",
    "既定ラベルを変換して assign_blame に渡し責任が0であることを確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_no_candidate_label_gives_no_blame() {
    using namespace kadoka::shogi::training;
    const std::vector<MoveRecord> moves{{4, "m4"}, {5, "m5"}, {6, "m6"}};

    BadMoveCandidateInput quiet;
    quiet.game_id = "game-quiet";
    quiet.ply = 6;
    quiet.eval_before_cp = 100.0;
    quiet.eval_after_cp = 90.0;
    expect(generate_bad_move_labels({quiet}, BadMoveThresholds{}).empty(), "quiet input should not be a candidate");

    const BadMoveLabel none;
    const std::vector<CollapseEvent> events{kadoka::blame::to_collapse_event(none)};
    const BlameResult result = assign_blame(moves, events, BlameConfig{});
    expect(result.shares.empty(), "zero severity label must not produce blame");
}

/*
{
  "責務": { "test_default_window_excludes_collapse_move": "既定の設定が6手まで遡り、崩壊の手自体には配らないことを検証する" },
  "処理": [
    "崩壊の手数を含む8手の一覧を作る",
    "既定の設定で配分し、対象の手と減衰の割合を確認する"
  ],
  "引数": {},
  "戻り値": []
}
*/
void test_default_window_excludes_collapse_move() {
    const std::vector<MoveRecord> moves = {{0, "a"}, {1, "b"}, {2, "c"}, {3, "d"},
                                           {4, "e"}, {5, "f"}, {6, "g"}, {7, "h"}};
    const BlameResult result = assign_blame(moves, std::vector<CollapseEvent>{{7, 1.0}}, BlameConfig{});

    expect(result.shares.size() == 6, "default horizon must reach six moves back");
    expect(result.shares.front().ply == 1 && result.shares.back().ply == 6, "collapse move must be excluded");
    expect(near(result.shares[4].blame / result.shares[5].blame, 0.6), "default discount must be 0.6");
}

} /* namespace */

int main() {
    test_default_window_excludes_collapse_move();
    test_single_event_total_equals_severity();
    test_horizon_limits_window();
    test_far_candidates_do_not_underflow();
    test_unattributed_event_is_counted();
    test_blame_accumulates_across_events();
    test_zero_severity_is_skipped();
    test_invalid_input_is_rejected();
    test_label_to_collapse_event_keeps_ply_and_severity();
    test_converted_labels_feed_blame();
    test_converted_out_of_range_severity_is_rejected();
    test_generated_label_is_not_saturated_in_blame();
    test_no_candidate_label_gives_no_blame();
    std::cout << "kadoka_blame_test passed\n";
    return 0;
}
