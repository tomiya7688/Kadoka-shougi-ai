#include "kadoka/training/bad_move_label.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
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
        .judge_id = "test-judge",
        .judge_version = "1",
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
//   責務: [test_judge_fields_carry_over: 判定元の識別子とバージョンが出力に引き継がれ、空の判定元が拒否されることを確認する],
//   処理: [1: 判定元を指定した候補を生成し、出力に同じ値が入ることを確認する 2: 判定元の識別子・バージョンをそれぞれ空にした入力が invalid_argument になることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_judge_fields_carry_over() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-judge", 70);
    input.eval_before_cp = 1000.0;
    input.eval_after_cp = 0.0;
    input.judge_id = "judge-x";
    input.judge_version = "v2";

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    check(labels.size() == 1, "judge test input should be a candidate");
    check(labels[0].judge_id == "judge-x" && labels[0].judge_version == "v2",
          "judge_id and judge_version should carry over");

    auto no_id = make_input("game-judge", 71);
    no_id.judge_id.clear();
    check(throws_invalid_argument([&] { generate_bad_move_labels({no_id}, BadMoveThresholds{}); }),
          "empty judge_id should be rejected even when not a candidate");

    auto no_version = make_input("game-judge", 72);
    no_version.judge_version.clear();
    check(throws_invalid_argument([&] { generate_bad_move_labels({no_version}, BadMoveThresholds{}); }),
          "empty judge_version should be rejected");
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

// {
//   責務: [test_severity_is_not_saturated: 閾値付近で深刻度が0.5前後になり、閾値の数倍でも1未満で大きくなり続けることを確認する],
//   処理: [1: 評価の急落が閾値ちょうどの候補を判定し深刻度0.5を確認する 2: 駒損が閾値の5倍・10倍で深刻度が増え、1未満であることを確認する 3: 玉の安全度低下が閾値超えで0.5前後であることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_severity_is_not_saturated() {
    using namespace kadoka::shogi::training;
    auto eval = make_input("game-20", 80);
    eval.eval_before_cp = 400.0;
    eval.eval_after_cp = 100.0; // 急落 300 = 閾値ちょうど。r = 1 なので深刻度 0.5

    auto loss5 = make_input("game-21", 81);
    loss5.material_loss = 5.0; // 閾値の5倍。r = 5 なので深刻度 5/6

    auto loss10 = make_input("game-25", 83);
    loss10.material_loss = 10.0; // 閾値の10倍。r = 10 なので深刻度 10/11

    auto king = make_input("game-22", 82);
    king.king_safety_drop_cp = 201.0; // 閾値超え。r = 1.005

    const auto labels = generate_bad_move_labels({eval, loss5, loss10, king}, BadMoveThresholds{});
    check(labels.size() == 4, "all four inputs should be candidates");
    for (const BadMoveLabel& label : labels) {
        check(std::isfinite(label.severity) && label.severity >= 0.0 && label.severity < 1.0,
              "severity should be finite and within [0, 1)");
    }
    check(std::fabs(labels[0].severity - 0.5) < 1e-12, "boundary candidate (r = 1) should have severity 0.5");
    check(std::fabs(labels[1].severity - 5.0 / 6.0) < 1e-12, "r = 5 should give severity 5/6");
    check(std::fabs(labels[2].severity - 10.0 / 11.0) < 1e-12, "r = 10 should give severity 10/11");
    check(labels[1].severity < labels[2].severity, "severity should keep growing above the threshold");
    check(std::fabs(labels[3].severity - 0.5) < 0.01, "slightly above threshold should stay near 0.5");
}

// {
//   責務: [test_severity_stays_below_one_for_huge_ratio: 極端に大きい比率でも深刻度が有限で1未満に収まることを確認する],
//   処理: [1: 駒損が閾値の1e300倍になる入力を判定する 2: 閾値が極小で比率が無限大になる入力を判定する 3: どちらも有限で1未満かつ1に近いことを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_severity_stays_below_one_for_huge_ratio() {
    using namespace kadoka::shogi::training;
    auto huge = make_input("game-26", 84);
    huge.material_loss = 1e300;

    BadMoveThresholds tiny;
    tiny.material_loss_threshold = 1e-10;
    auto overflow = make_input("game-27", 85);
    overflow.material_loss = 1e308; // 1e308 / 1e-10 は無限大になる

    const auto labels = generate_bad_move_labels({huge, overflow}, tiny);
    check(labels.size() == 2, "huge inputs should be candidates");
    for (const BadMoveLabel& label : labels) {
        check(std::isfinite(label.severity) && label.severity < 1.0 && label.severity > 0.9,
              "huge ratio severity should be finite, below 1, and near 1");
    }
}

// {
//   責務: [test_no_candidate_has_zero_severity: 候補なしの局面はラベルを作らず、既定のラベルの深刻度が0であることを確認する],
//   処理: [1: 全条件が閾値未満の入力を判定する 2: ラベルが作られないことを確認する 3: 既定のラベルの深刻度が0であることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_no_candidate_has_zero_severity() {
    using namespace kadoka::shogi::training;
    const auto labels = generate_bad_move_labels({make_input("game-28", 86)}, BadMoveThresholds{});
    check(labels.empty(), "non-candidate input should not produce a label");
    const BadMoveLabel none;
    check(none.severity == 0.0, "default label severity should be 0");
}

// {
//   責務: [test_zero_threshold_severity: 閾値が0の時の深刻度の扱いを確認する],
//   処理: [1: 評価の急落閾値を0にし、急落量0と正の急落量の入力を判定する 2: 0は深刻度0、正は比率1で深刻度0.5になることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_zero_threshold_severity() {
    using namespace kadoka::shogi::training;
    BadMoveThresholds zero;
    zero.eval_drop_threshold_cp = 0.0;

    auto flat = make_input("game-23", 90);
    flat.eval_before_cp = 100.0;
    flat.eval_after_cp = 100.0; // 急落量0は閾値0以上なので候補
    flat.confidence = 0.9;

    auto drop = make_input("game-24", 91);
    drop.eval_before_cp = 100.0;
    drop.eval_after_cp = 50.0; // 急落量50。閾値0の時は比率1（深刻度0.5）

    const auto labels = generate_bad_move_labels({flat, drop}, zero);
    check(labels.size() == 2, "zero threshold should make both inputs candidates");
    check(labels[0].severity == 0.0, "zero drop with zero threshold should have severity 0");
    check(std::fabs(labels[1].severity - 0.5) < 1e-12, "positive drop with zero threshold should have severity 0.5");
    // 深刻度は信頼度を使わず、信頼度は入力の値をそのまま引き継ぐ
    check(labels[0].confidence == 0.9, "confidence should carry over and not be used for severity");
}

// {
//   責務: [test_confidence_does_not_change_severity: 信頼度だけが違う同一条件の入力で深刻度が同じになることを確認する（#52 の文書の要求）],
//   処理: [1: 同じ評価・駒損・玉の安全度で信頼度だけ異なる2件を作る 2: 両方を生成し深刻度が一致することを確認する 3: 信頼度がそれぞれ入力の値のまま残ることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_confidence_does_not_change_severity() {
    using namespace kadoka::shogi::training;
    BadMoveThresholds thresholds;

    auto low = make_input("game-26", 92);
    low.eval_before_cp = 500.0;
    low.eval_after_cp = 100.0; // 急落量400。閾値300の1.33倍
    low.confidence = 0.1;

    auto high = low;
    high.ply = 93;
    high.confidence = 0.95;

    const auto labels = generate_bad_move_labels({low, high}, thresholds);
    check(labels.size() == 2, "both inputs with the same condition should be candidates");
    check(labels[0].severity == labels[1].severity, "confidence must not change severity");
    check(labels[0].confidence == 0.1 && labels[1].confidence == 0.95, "confidence should carry over unchanged");
}

// {
//   責務: [test_facts_carry_over: 候補のラベルが急落量・駒損・玉の安全度低下の事実値を持つことを確認する],
//   処理: [1: 駒損だけで候補になり評価が改善した入力を作る 2: 事実値が打ち切られず、そのまま出力されることを確認する],
//   引数: [なし],
//   戻り値: []
// }
void test_facts_carry_over() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-facts", 12);
    input.eval_before_cp = 100.0;
    input.eval_after_cp = 350.0;
    input.material_loss = 3.0;
    input.king_safety_drop_cp = -40.0;

    const auto labels = generate_bad_move_labels({input}, BadMoveThresholds{});
    check(labels.size() == 1, "material loss should make a candidate");
    check(labels[0].eval_drop_cp == -250.0, "eval drop fact should keep the improvement as negative");
    check(labels[0].material_loss == 3.0, "material loss fact should carry over");
    check(labels[0].king_safety_drop_cp == -40.0, "king safety fact should carry over");
}

// {
//   責務: [test_load_thresholds_from_json: 正しい設定JSONから3つの閾値が読み込まれることを確認する],
//   処理: [1: 3つのキーを持つJSONを読み込む 2: 各閾値が記載どおりの値になることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_load_thresholds_from_json() {
    using namespace kadoka::shogi::training;
    const auto thresholds = load_bad_move_thresholds_from_json(
        R"({"eval_drop_threshold_cp": 150, "material_loss_threshold": 2.5, "king_safety_drop_threshold_cp": 80})");
    check(thresholds.eval_drop_threshold_cp == 150.0, "eval drop threshold should be loaded");
    check(thresholds.material_loss_threshold == 2.5, "material loss threshold should be loaded");
    check(thresholds.king_safety_drop_threshold_cp == 80.0, "king safety threshold should be loaded");

    // 指数表記と、キーの順序の違いも受理する。
    const auto exponent = load_bad_move_thresholds_from_json(
        R"({"king_safety_drop_threshold_cp": 2e2, "material_loss_threshold": 1, "eval_drop_threshold_cp": 3E2})");
    check(exponent.eval_drop_threshold_cp == 300.0, "exponent notation should be loaded");
    check(exponent.king_safety_drop_threshold_cp == 200.0, "key order should not matter");
}

// {
//   責務: [test_load_thresholds_rejects_invalid_config: 不正な設定JSONを読み込みで拒否することを確認する],
//   処理: [1: 構文違反・キーの欠落・余分な・重複・型違い・負・非有限・上限超過の入力を与える 2: いずれも invalid_argument になることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_load_thresholds_rejects_invalid_config() {
    using namespace kadoka::shogi::training;
    const std::string valid_rest = R"("material_loss_threshold": 1, "king_safety_drop_threshold_cp": 200)";
    check(throws_invalid_argument([] { load_bad_move_thresholds_from_json(""); }), "empty text should be rejected");
    check(throws_invalid_argument([] { load_bad_move_thresholds_from_json("{"); }), "syntax error should be rejected");
    check(throws_invalid_argument([] { load_bad_move_thresholds_from_json("[]"); }),
          "non-object config should be rejected");
    check(throws_invalid_argument([&] { load_bad_move_thresholds_from_json("{" + valid_rest + "}"); }),
          "missing eval drop key should be rejected (no silent default)");
    check(throws_invalid_argument([&] {
              load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": 300, )" + valid_rest +
                                                 R"(, "eval_drop_threshold": 300})");
          }),
          "unknown key (misspelled) should be rejected");
    check(throws_invalid_argument([&] {
              load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": 300, "eval_drop_threshold_cp": 1, )" +
                                                 valid_rest + "}");
          }),
          "duplicate key should be rejected");
    check(throws_invalid_argument(
              [&] { load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": "300", )" + valid_rest + "}"); }),
          "string value should be rejected");
    check(throws_invalid_argument(
              [&] { load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": true, )" + valid_rest + "}"); }),
          "boolean value should be rejected");
    check(throws_invalid_argument(
              [&] { load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": -1, )" + valid_rest + "}"); }),
          "negative threshold should be rejected");
    check(throws_invalid_argument(
              [&] { load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": 1e999, )" + valid_rest + "}"); }),
          "overflowing threshold should be rejected as infinite");
    check(throws_invalid_argument([&] {
              load_bad_move_thresholds_from_json(R"({"eval_drop_threshold_cp": 300, )" + valid_rest + "} trailing");
          }),
          "trailing data should be rejected");
    check(throws_invalid_argument([&] { load_bad_move_thresholds_from_json(std::string(5000, ' ') + "{}"); }),
          "input over the size limit should be rejected");
}

// {
//   責務: [test_loaded_thresholds_change_candidacy: 読み込んだ閾値が候補の判定に使われることを確認する],
//   処理: [1: 評価の急落量200の入力を作る 2: 既定の閾値300では候補にならず、設定の150では候補になることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_loaded_thresholds_change_candidacy() {
    using namespace kadoka::shogi::training;
    auto input = make_input("game-config", 60);
    input.eval_before_cp = 300.0;
    input.eval_after_cp = 100.0;
    const std::vector<BadMoveCandidateInput> inputs{input};

    check(generate_bad_move_labels(inputs, BadMoveThresholds{}).empty(),
          "default threshold should not make a 200cp drop a candidate");
    const auto loaded = load_bad_move_thresholds_from_json(
        R"({"eval_drop_threshold_cp": 150, "material_loss_threshold": 1, "king_safety_drop_threshold_cp": 200})");
    const auto labels = generate_bad_move_labels(inputs, loaded);
    check(labels.size() == 1, "loaded threshold should make the 200cp drop a candidate");
    check(labels[0].reasons == std::vector<std::string>{"eval_drop"}, "reason should be eval_drop");
}

// {
//   責務: [test_load_thresholds_from_missing_file: 存在しない設定ファイルを読み込みで拒否することを確認する],
//   処理: [1: 存在しないパスを読み込む 2: std::runtime_error になることを確認する],
//   引数: [],
//   戻り値: []
// }
void test_load_thresholds_from_missing_file() {
    using namespace kadoka::shogi::training;
    bool threw_runtime_error = false;
    try {
        load_bad_move_thresholds_from_file("/nonexistent/kadoka_bad_move_thresholds_missing.json");
    } catch (const std::runtime_error&) {
        threw_runtime_error = true;
    }
    check(threw_runtime_error, "missing config file should raise runtime_error");
}

int main() {
    try {
        test_facts_carry_over();
        test_load_thresholds_from_json();
        test_load_thresholds_rejects_invalid_config();
        test_loaded_thresholds_change_candidacy();
        test_load_thresholds_from_missing_file();
        test_confidence_does_not_change_severity();
        test_severity_is_not_saturated();
        test_severity_stays_below_one_for_huge_ratio();
        test_no_candidate_has_zero_severity();
        test_zero_threshold_severity();
        test_eval_drop_candidate();
        test_material_loss_candidate();
        test_king_safety_candidate();
        test_multiple_reasons_and_order();
        test_judge_fields_carry_over();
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
