#include "kadoka/present_reasoner/present_reasoner.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

using kadoka::present_reasoner::hanging_balance_cp;
using kadoka::present_reasoner::is_pass_converged;
using kadoka::present_reasoner::make_present_only_input;
using kadoka::present_reasoner::passes_within_budget;
using kadoka::present_reasoner::PresentDecision;
using kadoka::present_reasoner::PresentOnlyInput;
using kadoka::present_reasoner::PresentReasonerConfig;
using kadoka::present_reasoner::PresentStaticReasoner;
using kadoka::present_reasoner::static_material_value_cp;
using kadoka::present_reasoner::validate_present_only_input;
using kadoka::shogi::Move;
using kadoka::shogi::Position;
using kadoka::shogi::Square;

/*
{
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "引数": {
    "condition": "期待する条件",
    "message": "失敗時の理由"
  },
  "エラー": { "std::runtime_error": "条件が偽のとき" }
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "test_startpos_input": "平手局面から入力を作り、合法手数と検査の通過を確かめる" },
  "処理": [
    "平手局面の入力を作る",
    "合法手が30手あり、検査を通ることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_startpos_input() {
    const PresentOnlyInput input = make_present_only_input(Position::startpos());
    require(input.legal_actions.size() == 30, "startpos should have 30 legal moves");
    validate_present_only_input(input);
}

/*
{
  "責務": { "test_material_is_side_relative": "素材収支が手番側の視点で符号を変えることを確かめる" },
  "処理": [
    "先手が持ち駒の飛車を持つ局面を、先手番と後手番で評価する",
    "先手番は+1000、後手番は-1000になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_material_is_side_relative() {
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 b R 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/9/9/9/9/4K4 w R 1");
    require(static_material_value_cp(black_to_move) == 1000, "black rook in hand should be +1000 for black");
    require(static_material_value_cp(white_to_move) == -1000, "black rook in hand should be -1000 for white");
}

/*
{
  "責務": { "test_capture_is_preferred": "取れる駒がある局面で、取る手が選ばれることを確かめる" },
  "処理": [
    "先手の飛車が後手の歩を取れる局面を作る",
    "選ばれた手が移動先5五（後手の歩）への手であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_capture_is_preferred() {
    const Position position = Position::from_sfen("4k4/9/9/9/4p4/9/9/4R4/4K4 b - 1");
    const PresentStaticReasoner reasoner(PresentReasonerConfig{});
    const PresentDecision decision = reasoner.decide(make_present_only_input(position));
    require(decision.action_index.has_value(), "a legal move should be selected");
    const PresentOnlyInput input = make_present_only_input(position);
    const Move& chosen = input.legal_actions[*decision.action_index];
    require(chosen.to == Square{5, 5}, "the rook should capture the pawn on 5e");
    require(decision.action_scores[*decision.action_index] == 100.0, "capturing a pawn should score 100");
}

/*
{
  "責務": { "test_promotion_is_preferred": "成れる手の利得が、成らない手より高く選ばれることを確かめる" },
  "処理": [
    "先手の銀が敵陣へ入れる局面を作る",
    "選ばれた手が成りの手であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_promotion_is_preferred() {
    const Position position = Position::from_sfen("4k4/9/9/4S4/9/9/9/9/4K4 b - 1");
    const PresentStaticReasoner reasoner(PresentReasonerConfig{});
    const PresentOnlyInput input = make_present_only_input(position);
    const PresentDecision decision = reasoner.decide(input);
    require(decision.action_index.has_value(), "a legal move should be selected");
    const Move& chosen = input.legal_actions[*decision.action_index];
    require(chosen.promote, "the silver should promote when entering the zone");
    require(decision.action_scores[*decision.action_index] == 50.0, "promotion gain should be 600 - 550");
}

/*
{
  "責務": { "test_ties_pick_first": "同点の行動があれば先頭の行動が選ばれることを確かめる" },
  "処理": [
    "平手局面では取る手も成る手も無く、全手が同点になる",
    "先頭の行動（添字0）が選ばれることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_ties_pick_first() {
    const PresentStaticReasoner reasoner(PresentReasonerConfig{});
    const PresentDecision decision = reasoner.decide(make_present_only_input(Position::startpos()));
    require(decision.action_index.has_value() && *decision.action_index == 0, "a tie should pick the first action");
    require(decision.value_cp == 0, "startpos material should be balanced");
}

/*
{
  "責務": { "test_pass_limits": "段数の範囲と収束の記録を確かめる" },
  "処理": [
    "段数0と段数33は拒否されることを確かめる",
    "段数1は1段だけ回し、収束しないことを確かめる",
    "段数4は2段目で収束して止まることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_pass_limits() {
    bool rejected_zero = false;
    bool rejected_over_max = false;
    try {
        const PresentStaticReasoner zero(PresentReasonerConfig{0});
        (void)zero;
    } catch (const std::invalid_argument&) {
        rejected_zero = true;
    }
    try {
        const PresentStaticReasoner over(PresentReasonerConfig{33});
        (void)over;
    } catch (const std::invalid_argument&) {
        rejected_over_max = true;
    }
    require(rejected_zero, "passes=0 should be rejected");
    require(rejected_over_max, "passes above kMaxPasses should be rejected");

    const PresentOnlyInput input = make_present_only_input(Position::startpos());
    const PresentDecision single = PresentStaticReasoner(PresentReasonerConfig{1}).decide(input);
    require(single.passes_run == 1 && !single.converged, "one pass should not report convergence");
    const PresentDecision four = PresentStaticReasoner(PresentReasonerConfig{4}).decide(input);
    require(four.passes_run == 2 && four.converged, "static passes should converge at the second pass");
    require(four.pass_values.size() == 2, "pass values should be recorded for each run pass");
    // 収束は評価値と最善行動の両方で判定し、段ごとの最善行動を記録する（#414 の StaticConvergence の v0 版）。
    require(four.pass_top_actions.size() == 2, "top actions should be recorded for each run pass");
    require(four.pass_top_actions[0] == four.action_index && four.pass_top_actions[1] == four.action_index,
            "the recorded top action of each pass should match the chosen action");
}

/*
{
  "責務": { "test_stop_reason_and_cancel": "停止理由・版の記録と、取消の旗が真なら行動を返さずに止まることを確かめる" },
  "処理": [
    "段数1の判断は上限到達、段数4の判断は収束として記録されることを確かめる",
    "判断に版の名前が載ることを確かめる",
    "取消の旗が真の状態で動かすと、段を回さず行動も返さないことを確かめる",
    "取消の旗が偽の状態では取消と同じ判断にならないことを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_stop_reason_and_cancel() {
    const PresentOnlyInput input = make_present_only_input(Position::startpos());
    const PresentDecision limited = PresentStaticReasoner(PresentReasonerConfig{1}).decide(input);
    require(limited.stop_reason == kadoka::present_reasoner::StopReason::PassLimit,
            "one pass should stop at the pass limit");
    const PresentDecision converged = PresentStaticReasoner(PresentReasonerConfig{4}).decide(input);
    require(converged.stop_reason == kadoka::present_reasoner::StopReason::Converged,
            "static passes should stop by convergence");
    require(std::string(converged.version) == kadoka::present_reasoner::kPresentReasonerVersion,
            "decision should carry the version");

    std::atomic<bool> cancel_on{true};
    const PresentDecision cancelled = PresentStaticReasoner(PresentReasonerConfig{4}).decide(input, &cancel_on);
    require(cancelled.stop_reason == kadoka::present_reasoner::StopReason::Cancelled,
            "a set cancel flag should stop the run");
    require(cancelled.passes_run == 0 && cancelled.pass_values.empty(), "a cancelled run should not run any pass");
    require(!cancelled.action_index.has_value() && cancelled.action_scores.empty(),
            "a cancelled run should not return an action");

    std::atomic<bool> cancel_off{false};
    const PresentDecision not_cancelled = PresentStaticReasoner(PresentReasonerConfig{4}).decide(input, &cancel_off);
    require(not_cancelled.stop_reason == kadoka::present_reasoner::StopReason::Converged,
            "a clear cancel flag should not stop the run");
    require(not_cancelled.action_index.has_value(), "a clear cancel flag should return an action");
}

/*
{
  "責務": { "test_terminal_position_has_no_candidates":"合法手が無い終局の局面では、候補の無い判断を返すことを確かめる" },
  "処理": [
    "合法手が無い局面（白玉が1a、黒金が1b、黒香が1c）を作り、合法手が空であることを確かめる",
    "空の入力で推論器を動かし、行動が無く、段数と評価が記録されることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の局面だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_terminal_position_has_no_candidates() {
    // #414 終局（詰み）の局面。後手番の玉は逃げも取りも遮りもできない。
    const Position mated = Position::from_sfen("k8/G8/L8/9/9/9/9/9/4K4 w - 1");
    const PresentOnlyInput input = make_present_only_input(mated);
    require(input.legal_actions.empty(), "the mated position should have no legal actions");

    const PresentDecision decision = PresentStaticReasoner(PresentReasonerConfig{2}).decide(input);
    require(!decision.action_index.has_value(), "a terminal position should not choose an action");
    require(decision.action_scores.empty(), "a terminal position should have no action scores");
    require(decision.passes_run == 2 && decision.converged, "static passes should still run on a terminal position");
}

/*
{
  "責務": { "test_rejects_non_legal_actions": "合法手でない行動や個数の違う入力を拒否することを確かめる" },
  "処理": [
    "合法手の1つを別の手に置き換えた入力を拒否する",
    "合法手を1つ減らした入力を拒否する"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_rejects_non_legal_actions() {
    PresentOnlyInput tampered = make_present_only_input(Position::startpos());
    tampered.legal_actions[0].to = Square{5, 5};
    bool rejected_illegal = false;
    try {
        validate_present_only_input(tampered);
    } catch (const std::invalid_argument&) {
        rejected_illegal = true;
    }
    require(rejected_illegal, "a non-legal action should be rejected");

    PresentOnlyInput shortened = make_present_only_input(Position::startpos());
    shortened.legal_actions.pop_back();
    bool rejected_size = false;
    try {
        validate_present_only_input(shortened);
    } catch (const std::invalid_argument&) {
        rejected_size = true;
    }
    require(rejected_size, "a shortened action list should be rejected");
}

} // namespace

/*
{
  "責務": { "test_hanging_balance_counts_undefended_pieces": "守られていない駒を取れる側に、その駒の価値の収支が付くことを確かめる" },
  "処理": [
    "先手の飛が後手の金を守られずに狙う局面を作る",
    "手番を先手にすると +600、後手にすると -600 になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_hanging_balance_counts_undefended_pieces() {
    const Position black_to_move = Position::from_sfen("9/9/9/9/4g4/9/9/4R4/4K4 b - 1");
    require(hanging_balance_cp(black_to_move) == 600, "the undefended gold should add 600 for black");
    const Position white_to_move = Position::from_sfen("9/9/9/9/4g4/9/9/4R4/4K4 w - 1");
    require(hanging_balance_cp(white_to_move) == -600, "the same gold should subtract 600 for white");
}

/*
{
  "責務": { "test_hanging_balance_skips_defended_pieces": "守られている駒は収支に入らないことを確かめる" },
  "処理": [
    "後手の金を後手の玉が守る局面を作る",
    "手番を先手にして収支が 0 になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_hanging_balance_skips_defended_pieces() {
    const Position position = Position::from_sfen("9/9/9/5k3/4g4/9/9/4R4/4K4 b - 1");
    require(hanging_balance_cp(position) == 0, "a gold defended by its king should not count");
}

/*
{
  "責務": { "test_hanging_balance_startpos_is_zero": "平手局面には取れる駒が無いことを確かめる" },
  "処理": [
    "平手局面の収支を求める",
    "0 であることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_hanging_balance_startpos_is_zero() {
    require(hanging_balance_cp(Position::startpos()) == 0, "the start position should have no hanging piece");
}

/*
{
  "責務": { "test_pass_converged_rule": "収束の規則が、評価値と最善行動の両方の一致だけで真になることを確かめる" },
  "処理": [
    "両方が一致する場合に真になることを確かめる",
    "評価値だけ、または最善行動だけが違う場合に偽になることを確かめる",
    "最善行動が無い段（nullopt）同士は一致とし、片方だけの場合は偽になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_pass_converged_rule() {
    require(is_pass_converged(10, 10, std::optional<std::size_t>{3}, std::optional<std::size_t>{3}),
            "equal value and top should converge");
    require(!is_pass_converged(10, 11, std::optional<std::size_t>{3}, std::optional<std::size_t>{3}),
            "a changed value should not converge");
    require(!is_pass_converged(10, 10, std::optional<std::size_t>{3}, std::optional<std::size_t>{4}),
            "a changed top action should not converge");
    require(is_pass_converged(0, 0, std::nullopt, std::nullopt),
            "two passes without candidates should converge when the value is equal");
    require(!is_pass_converged(0, 0, std::nullopt, std::optional<std::size_t>{0}),
            "a pass without candidates and a pass with one should not converge");
}

/*
{
  "責務": { "test_budget_passes": "予算から段数を切り詰める純粋関数の値、下限、上限、拒否を確かめる" },
  "処理": [
    "予算が無い場合は要求段数をそのまま返すことを確かめる",
    "ノード予算と時間予算のそれぞれで段数が切り詰められることを確かめる",
    "両方の予算がある場合は小さい方になることを確かめる",
    "1段分に満たない予算でも 1 段を返すことを確かめる",
    "要求段数が範囲外、または1段あたりの費用が 0 の場合に拒否することを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_budget_passes() {
    require(passes_within_budget(8, std::nullopt, 0, std::nullopt, 0) == 8,
            "without budgets the requested passes should be kept");
    require(passes_within_budget(32, std::nullopt, 0, std::nullopt, 0) == 32,
            "kMaxPasses should be reachable without budgets");
    require(passes_within_budget(8, std::optional<std::uint64_t>{100}, 10, std::nullopt, 0) == 8,
            "a node budget of 100 at 10 per pass should allow 8 passes");
    require(passes_within_budget(16, std::optional<std::uint64_t>{100}, 10, std::nullopt, 0) == 10,
            "a node budget of 100 at 10 per pass should cap 16 passes to 10");
    require(passes_within_budget(16, std::nullopt, 0, std::optional<std::uint64_t>{35}, 10) == 3,
            "a time budget of 35 ms at 10 ms per pass should cap to 3 passes");
    require(passes_within_budget(16, std::optional<std::uint64_t>{100}, 10, std::optional<std::uint64_t>{20}, 10) == 2,
            "when both budgets are set the smaller cap should win");
    require(passes_within_budget(4, std::optional<std::uint64_t>{5}, 10, std::nullopt, 0) == 1,
            "a budget below one pass should still run one pass");
    require(passes_within_budget(32, std::optional<std::uint64_t>{1000000}, 1, std::nullopt, 0) == 32,
            "a large budget should not exceed kMaxPasses");

    bool rejected_requested_zero = false;
    bool rejected_requested_over_max = false;
    bool rejected_zero_node_cost = false;
    bool rejected_zero_time_cost = false;
    try {
        (void)passes_within_budget(0, std::nullopt, 0, std::nullopt, 0);
    } catch (const std::invalid_argument&) {
        rejected_requested_zero = true;
    }
    try {
        (void)passes_within_budget(33, std::nullopt, 0, std::nullopt, 0);
    } catch (const std::invalid_argument&) {
        rejected_requested_over_max = true;
    }
    try {
        (void)passes_within_budget(4, std::optional<std::uint64_t>{100}, 0, std::nullopt, 0);
    } catch (const std::invalid_argument&) {
        rejected_zero_node_cost = true;
    }
    try {
        (void)passes_within_budget(4, std::nullopt, 0, std::optional<std::uint64_t>{100}, 0);
    } catch (const std::invalid_argument&) {
        rejected_zero_time_cost = true;
    }
    require(rejected_requested_zero, "requested passes=0 should be rejected");
    require(rejected_requested_over_max, "requested passes above kMaxPasses should be rejected");
    require(rejected_zero_node_cost, "a zero node cost with a node budget should be rejected");
    require(rejected_zero_time_cost, "a zero time cost with a time budget should be rejected");
}

int main() {
    try {
        test_startpos_input();
        test_material_is_side_relative();
        test_capture_is_preferred();
        test_promotion_is_preferred();
        test_ties_pick_first();
        test_pass_limits();
        test_stop_reason_and_cancel();
        test_terminal_position_has_no_candidates();
        test_rejects_non_legal_actions();
        test_hanging_balance_counts_undefended_pieces();
        test_hanging_balance_skips_defended_pieces();
        test_hanging_balance_startpos_is_zero();
        test_pass_converged_rule();
        test_budget_passes();
    } catch (const std::exception& error) {
        std::cerr << "present_reasoner_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "present_reasoner_test passed\n";
    return EXIT_SUCCESS;
}
