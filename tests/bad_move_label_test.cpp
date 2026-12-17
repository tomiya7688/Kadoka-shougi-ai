#include "kadoka/training/bad_move_label.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 条件を確認する 2: falseなら失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [make_input: 既定で候補にならない入力を作る],
//   処理: [1: 評価・駒損・玉の安全度を全て閾値未満の値で埋める],
//   引数: [game_id: 対局の識別子] [ply: 手数],
//   戻り値: [input: 候補にならない基準の入力]
// }
kadoka::shogi::training::BadMoveCandidateInput make_input(std::string game_id, const std::uint64_t ply) {
    return {
        .game_id = std::move(game_id),
        .ply = ply,
        .eval_before_cp = 100.0,
        .eval_after_cp = 90.0,
        .material_loss = 0.0,
        .king_safety_drop_cp = 0.0,
        .confidence = 0.5,
        .provenance = "test",
    };
}

// {
//   責務: [expect_invalid_argument: 関数が invalid_argument を投げることを確認する],
//   処理: [1: 関数を呼ぶ 2: invalid_argument が投げられればtrueを返す],
//   引数: [action: 呼び出す処理],
//   戻り値: [bool: invalid_argument が投げられたか]
// }
template <typename Action> bool throws_invalid_argument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// {
//   責務: [test_eval_drop_candidate: 評価の急落だけで候補になることを確認する],
//   処理: [1: 急落量が閾値以上の入力を生成する 2: 候補とreasonsを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_eval_drop_candidate() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-1", 10);
    input.eval_before_cp = 500.0;
    input.eval_after_cp = 100.0; // 急落 400 >= 300

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    check(labels.size() == 1, "eval drop should produce one label");
    check(labels[0].reasons.size() == 1 && labels[0].reasons[0] == "eval_drop", "reason should be eval_drop");
}

// {
//   責務: [test_material_loss_candidate: 駒損だけで候補になることを確認する],
//   処理: [1: 駒損が閾値以上の入力を生成する 2: 候補とreasonsを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_material_loss_candidate() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-2", 12);
    input.material_loss = 1.0; // 閾値と同値なので候補

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    check(labels.size() == 1, "material loss should produce one label");
    check(labels[0].reasons.size() == 1 && labels[0].reasons[0] == "material_loss", "reason should be material_loss");
}

// {
//   責務: [test_king_safety_candidate: 玉の安全度低下だけで候補になることを確認する],
//   処理: [1: 玉の安全度低下が閾値以上の入力を生成する 2: 候補とreasonsを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_king_safety_candidate() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-3", 14);
    input.king_safety_drop_cp = 250.0;

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    check(labels.size() == 1, "king safety drop should produce one label");
    check(labels[0].reasons.size() == 1 && labels[0].reasons[0] == "king_safety_drop",
          "reason should be king_safety_drop");
}

// {
//   責務: [test_multiple_reasons_and_order: 複数条件の集計と入力順の維持を確認する],
//   処理: [1: 全条件を満たす入力と候補外の入力を並べる 2: 候補の順序・reasons・信頼度・由来を確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_multiple_reasons_and_order() {
    using namespace kadoka::shogi::training;
    auto first = make_input("game-A", 1);
    first.eval_before_cp = 1000.0;
    first.eval_after_cp = 0.0;
    first.material_loss = 2.0;
    first.king_safety_drop_cp = 500.0;
    first.confidence = 0.75;
    first.provenance = "source-a";

    const auto skipped = make_input("game-B", 2);

    auto third = make_input("game-C", 3);
    third.material_loss = 3.0;
    third.confidence = 0.0;
    third.provenance = "source-c";

    const auto labels = generate_bad_move_labels({first, skipped, third}, BadMoveThresholds{});
    check(labels.size() == 2, "two inputs should be candidates");
    check(labels[0].game_id == "game-A" && labels[0].ply == 1, "input order should be kept");
    check(labels[1].game_id == "game-C" && labels[1].ply == 3, "input order should be kept for second label");
    check(labels[0].reasons.size() == 3, "all matched reasons should be included");
    check(labels[0].reasons[0] == "eval_drop" && labels[0].reasons[1] == "material_loss" &&
              labels[0].reasons[2] == "king_safety_drop",
          "reasons should be in the documented order");
    check(labels[0].confidence == 0.75 && labels[0].provenance == "source-a",
          "confidence and provenance should carry over");
    check(labels[1].confidence == 0.0 && labels[1].provenance == "source-c", "boundary confidence 0 should carry over");
}

// {
//   責務: [test_non_candidate: どの条件も満たさない局面が候補にならないことを確認する],
//   処理: [1: 全条件が閾値未満の入力を生成する 2: 候補が0件であることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_non_candidate() {
    using namespace kadoka::shogi::training;
    const auto labels = generate_bad_move_labels({make_input("game-4", 20)}, BadMoveThresholds{});
    check(labels.empty(), "position below all thresholds should not be a candidate");
}

// {
//   責務: [test_threshold_changes_candidacy: 閾値を変えると候補の有無が変わることを確認する],
//   処理: [1: 同じ入力を異なる閾値で2回判定する 2: 候補の有無が変わることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_threshold_changes_candidacy() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-5", 30);
    input.eval_before_cp = 250.0;
    input.eval_after_cp = 0.0; // 急落 250

    BadMoveThresholds loose;
    loose.eval_drop_threshold_cp = 200.0;
    check(generate_bad_move_labels({input}, loose).size() == 1, "loose threshold should produce a candidate");

    BadMoveThresholds strict;
    strict.eval_drop_threshold_cp = 300.0;
    check(generate_bad_move_labels({input}, strict).empty(), "strict threshold should reject the candidate");
}

// {
//   責務: [test_invalid_thresholds: 負・非有限の閾値が拒否されることを確認する],
//   処理: [1: 各閾値に負・NaN・無限大を設定する 2: validate_thresholds と generate が invalid_argument を投げることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_invalid_thresholds() {
    using namespace kadoka::shogi::training;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const auto input = make_input("game-6", 40);

    BadMoveThresholds negative;
    negative.material_loss_threshold = -1.0;
    check(throws_invalid_argument([&] { validate_thresholds(negative); }), "negative threshold should be rejected");
    check(throws_invalid_argument([&] { generate_bad_move_labels({input}, negative); }),
          "generate should reject negative threshold");

    BadMoveThresholds not_a_number;
    not_a_number.eval_drop_threshold_cp = nan;
    check(throws_invalid_argument([&] { validate_thresholds(not_a_number); }), "NaN threshold should be rejected");

    BadMoveThresholds infinite;
    infinite.king_safety_drop_threshold_cp = inf;
    check(throws_invalid_argument([&] { generate_bad_move_labels({input}, infinite); }),
          "infinite threshold should be rejected");
}

// {
//   責務: [test_invalid_confidence: 範囲外・非有限の信頼度が拒否されることを確認する],
//   処理: [1: 信頼度に1超・負・NaNを設定する 2: generate が invalid_argument を投げることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_invalid_confidence() {
    using namespace kadoka::shogi::training;
    const double nan = std::numeric_limits<double>::quiet_NaN();

    auto above = make_input("game-7", 50);
    above.confidence = 1.5;
    check(throws_invalid_argument([&] { generate_bad_move_labels({above}, BadMoveThresholds{}); }),
          "confidence above 1 should be rejected");

    auto below = make_input("game-8", 51);
    below.confidence = -0.1;
    check(throws_invalid_argument([&] { generate_bad_move_labels({below}, BadMoveThresholds{}); }),
          "negative confidence should be rejected");

    auto not_a_number = make_input("game-9", 52);
    not_a_number.confidence = nan;
    check(throws_invalid_argument([&] { generate_bad_move_labels({not_a_number}, BadMoveThresholds{}); }),
          "NaN confidence should be rejected");
}

// {
//   責務: [test_non_finite_inputs: 評価値・駒損の非有限な入力が拒否されることを確認する],
//   処理: [1: NaNの eval_before_cp と無限大の material_loss を設定する 2: generate が invalid_argument を投げることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_non_finite_inputs() {
    using namespace kadoka::shogi::training;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    auto eval_nan = make_input("game-10", 60);
    eval_nan.eval_before_cp = nan;
    check(throws_invalid_argument([&] { generate_bad_move_labels({eval_nan}, BadMoveThresholds{}); }),
          "NaN eval_before_cp should be rejected");

    auto loss_inf = make_input("game-11", 61);
    loss_inf.material_loss = inf;
    check(throws_invalid_argument([&] { generate_bad_move_labels({loss_inf}, BadMoveThresholds{}); }),
          "infinite material_loss should be rejected");
}

// {
//   責務: [test_overflowing_eval_drop: 差分が桁あふれする評価値の入力が拒否されることを確認する],
//   処理: [1: 有限だが差が無限大になる eval_before_cp と eval_after_cp を設定する 2: generate が invalid_argument を投げることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_overflowing_eval_drop() {
    using namespace kadoka::shogi::training;
    auto overflow = make_input("game-12", 70);
    overflow.eval_before_cp = 1e308;
    overflow.eval_after_cp = -1e308;
    check(throws_invalid_argument([&] { generate_bad_move_labels({overflow}, BadMoveThresholds{}); }),
          "overflowing eval drop should be rejected");
}

int main() {
    try {
        test_eval_drop_candidate();
        test_material_loss_candidate();
        test_king_safety_candidate();
        test_multiple_reasons_and_order();
        test_non_candidate();
        test_threshold_changes_candidacy();
        test_invalid_thresholds();
        test_invalid_confidence();
        test_non_finite_inputs();
        test_overflowing_eval_drop();
    } catch (const std::exception& error) {
        std::cerr << "bad_move_label_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "bad_move_label_test passed\n";
    return 0;
}
