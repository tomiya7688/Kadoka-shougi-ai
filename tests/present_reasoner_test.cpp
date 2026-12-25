#include "kadoka/present_reasoner/present_reasoner.hpp"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using kadoka::present_reasoner::encode_present_features;
using kadoka::present_reasoner::hanging_balance_cp;
using kadoka::present_reasoner::kLatentEpsilon;
using kadoka::present_reasoner::kPresentFeatureDim;
using kadoka::present_reasoner::make_present_only_input;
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
    "段数4は差分が閾値を超えるため収束せず、4段回して止まることを確かめる",
    "段数32では差分の減衰により収束し、差分が段ごとに半分になることを確かめる"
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
    require(four.passes_run == 4 && !four.converged, "four passes should stop at the limit without convergence");
    require(four.pass_values.size() == 4, "pass values should be recorded for each run pass");
    // 収束は評価値・最善行動・潜在状態の差分の3条件で判定し、段ごとの最善行動を記録する（#414 の StaticConvergence）。
    require(four.pass_top_actions.size() == 4, "top actions should be recorded for each run pass");
    require(four.pass_top_actions[0] == four.action_index && four.pass_top_actions[3] == four.action_index,
            "the recorded top action of each pass should match the chosen action");
    require(four.pass_latent_deltas.size() == 4, "latent deltas should be recorded for each run pass");
    for (std::size_t t = 1; t < four.pass_latent_deltas.size(); ++t) {
        require(std::abs(four.pass_latent_deltas[t] - 0.5 * four.pass_latent_deltas[t - 1]) < 1e-12,
                "the latent delta should halve each pass with alpha 0.5");
    }

    const PresentDecision long_run = PresentStaticReasoner(PresentReasonerConfig{32}).decide(input);
    require(long_run.converged && long_run.stop_reason == kadoka::present_reasoner::StopReason::Converged,
            "a long run should converge once the latent delta is below epsilon");
    // 特徴は |x| <= 1 のため、差分は 0.5^t 以下で、10段目までに閾値を下回る。
    require(long_run.passes_run <= 10, "the latent delta should fall below epsilon by the tenth pass");
    require(long_run.pass_latent_deltas.back() <= kLatentEpsilon, "the last latent delta should be within epsilon");
}

/*
{
  "責務": { "test_static_evaluation_count": "静的評価の回数が実行段数と合法手数の積で記録されることを確かめる" },
  "処理": [
    "平手局面（合法手30）で3段回し、静的評価の回数が90になることを確かめる",
    "取消で止めた判断は静的評価の回数が0になることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_static_evaluation_count() {
    const PresentOnlyInput input = make_present_only_input(Position::startpos());
    const PresentDecision three = PresentStaticReasoner(PresentReasonerConfig{3}).decide(input);
    require(three.static_evaluations == 90, "3 passes over 30 legal moves should record 90 evaluations");
    std::atomic<bool> cancel_on{true};
    const PresentDecision cancelled = PresentStaticReasoner(PresentReasonerConfig{3}).decide(input, &cancel_on);
    require(cancelled.static_evaluations == 0, "a cancelled run should record no evaluations");
}

/*
{
  "責務": { "test_feature_encoding": "現在局面の特徴ベクトルが固定次元で、0〜1 に収まり、手番側と相手側の並びが入れ替わることを確かめる" },
  "処理": [
    "平手局面の特徴の次元が kPresentFeatureDim（19）であることを確かめる",
    "全項目が 0 以上 1 以下であることを確かめる",
    "同じ局面を先手番と後手番で符号化すると、手番側と相手側の9項目が入れ替わり、攻撃の辺は同じになることを確かめる"
  ],
  "引数": {},
  "戻り値": {},
  "副作用": { "なし": "テスト内の値だけを使う" },
  "エラー": { "std::runtime_error": "期待と違う場合" }
}
*/
void test_feature_encoding() {
    require(kPresentFeatureDim == 19, "the feature dimension should be 19");
    const Position black_to_move = Position::from_sfen("4k4/9/9/9/4p4/9/9/4R4/4K4 b - 1");
    const Position white_to_move = Position::from_sfen("4k4/9/9/9/4p4/9/9/4R4/4K4 w - 1");
    const auto black_features = encode_present_features(black_to_move);
    const auto white_features = encode_present_features(white_to_move);
    for (std::size_t i = 0; i < kPresentFeatureDim; ++i) {
        require(black_features[i] >= 0.0 && black_features[i] <= 1.0, "features should be within [0, 1]");
    }
    for (std::size_t i = 0; i < 9; ++i) {
        require(black_features[i] == white_features[i + 9] && black_features[i + 9] == white_features[i],
                "side and opponent blocks should swap with the side to move");
    }
    require(black_features[18] == white_features[18], "the attack edge count should not depend on the side to move");
    require(black_features[0] > 0.0, "the side to move should have material on the board");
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
    const PresentDecision converged = PresentStaticReasoner(PresentReasonerConfig{32}).decide(input);
    require(converged.stop_reason == kadoka::present_reasoner::StopReason::Converged,
            "static passes should stop by convergence");
    require(std::string(converged.version) == kadoka::present_reasoner::kPresentReasonerVersion,
            "decision should carry the version");

    std::atomic<bool> cancel_on{true};
    const PresentDecision cancelled = PresentStaticReasoner(PresentReasonerConfig{32}).decide(input, &cancel_on);
    require(cancelled.stop_reason == kadoka::present_reasoner::StopReason::Cancelled,
            "a set cancel flag should stop the run");
    require(cancelled.passes_run == 0 && cancelled.pass_values.empty(), "a cancelled run should not run any pass");
    require(!cancelled.action_index.has_value() && cancelled.action_scores.empty(),
            "a cancelled run should not return an action");

    std::atomic<bool> cancel_off{false};
    const PresentDecision not_cancelled = PresentStaticReasoner(PresentReasonerConfig{32}).decide(input, &cancel_off);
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
    require(decision.passes_run == 2 && !decision.converged, "static passes should still run on a terminal position");
    require(decision.static_evaluations == 0, "a terminal position should record no static evaluations");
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
        test_static_evaluation_count();
        test_feature_encoding();
    } catch (const std::exception& error) {
        std::cerr << "present_reasoner_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "present_reasoner_test passed\n";
    return EXIT_SUCCESS;
}
