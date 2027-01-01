#include "kadoka/distill/privileged_distill.hpp"

#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::distill::distill_kl_loss;
using kadoka::distill::distill_loss;
using kadoka::distill::DistillSample;
using kadoka::distill::FeatureField;
using kadoka::distill::find_privileged_leaks;
using kadoka::distill::InformationScope;
using kadoka::distill::make_distill_sample;
using kadoka::distill::student_visible_fields;
using kadoka::distill::TargetProvenance;
using kadoka::distill::TeacherTarget;
using kadoka::distill::validate_distill_sample;
using kadoka::distill::validate_feature_fields;
using kadoka::distill::validate_teacher_target;

/* {
  "責務": { "require": "条件が偽なら失敗理由を付けて例外を送出する" },
  "引数": { "condition": "期待する条件", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "条件が偽のとき" }
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": { "expect_throw": "関数が指定の例外型を送出することを確認する" },
  "処理": ["1: 関数を実行する", "2: 指定の例外型を捕まえたら成功とする", "3: 例外が無い、または別の型なら失敗とする"],
  "引数": { "action": "実行する関数", "message": "失敗理由" },
  "戻り値": {},
  "エラー": { "std::runtime_error": "期待の例外が送出されなかったとき" }
} */
template <typename Exception> void expect_throw(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(message + "（例外が送出されなかった）");
}

/* {
  "責務": { "field": "テスト用に項目を作る" },
  "引数": { "name": "項目名", "scope": "情報の範囲" },
  "戻り値": { "field": "作った項目" }
} */
FeatureField field(const std::string& name, const InformationScope scope) {
    return FeatureField{name, scope};
}

/* {
  "責務": { "valid_target": "テスト用に有効な教師の目標を作る" },
  "引数": { "sample_id": "sample の識別子", "privileged": "教師が使った学習時専用項目の一覧" },
  "戻り値": { "target": "3候補の有効な目標" }
} */
TeacherTarget valid_target(const std::string& sample_id, const std::vector<std::string>& privileged) {
    TeacherTarget target;
    target.sample_id = sample_id;
    target.probabilities = {0.5, 0.25, 0.25};
    target.provenance = TargetProvenance{"teacher-search-depth8", privileged};
    return target;
}

/* {
  "責務": { "test_visible_fields_keep_order": "生徒の項目が観測可能なものだけで、入力の順序を保つことを確認する" },
  "処理": ["1: 観測可能と学習時専用を混ぜた入力を作る", "2: 取り出し結果の名前と順序を確認する"]
} */
void test_visible_fields_keep_order() {
    const std::vector<FeatureField> fields{
        field("board", InformationScope::observable),
        field("opponent_hand", InformationScope::privileged),
        field("hand_count", InformationScope::observable),
        field("future_piece", InformationScope::privileged),
    };
    const auto visible = student_visible_fields(fields);
    require(visible.size() == 2, "観測可能な項目だけが残るべき");
    require(visible[0].name == "board" && visible[1].name == "hand_count", "入力の順序を保つべき");
}

/* {
  "責務": { "test_make_sample_removes_privileged": "教師専用項目が生徒の入力から除かれ、混入が無いことを確認する" },
  "処理": ["1: 教師の全項目と目標を作る", "2: sample を作る", "3: 生徒の入力に学習時専用項目が無いことを確認する"]
} */
void test_make_sample_removes_privileged() {
    const auto sample = make_distill_sample(
        "s1", {field("board", InformationScope::observable), field("opponent_hand", InformationScope::privileged)},
        valid_target("s1", {"opponent_hand"}));
    require(sample.teacher_fields.size() == 2, "教師は全項目を受け取るべき");
    require(sample.student_fields.size() == 1 && sample.student_fields[0].name == "board",
            "生徒は観測可能な項目だけを受け取るべき");
    require(find_privileged_leaks(sample.student_fields, sample.target.provenance).empty(),
            "生徒の入力に混入があってはならない");
}

/* {
  "責務": { "test_leak_detection": "混入の検出が scope と provenance の両方を見ること、結果が整列・重複なしであることを確認する" },
  "処理": ["1: scope が privileged の項目を検出する", "2: 観測可能でも provenance の項目は検出する", "3: 結果を整列・重複なしで確認する"]
} */
void test_leak_detection() {
    const TargetProvenance provenance{"teacher", {"next_board", "opponent_hand"}};
    const std::vector<FeatureField> student{
        field("zeta", InformationScope::privileged),
        field("next_board", InformationScope::observable),
        field("opponent_hand", InformationScope::privileged),
        field("board", InformationScope::observable),
    };
    const auto leaks = find_privileged_leaks(student, provenance);
    require(leaks.size() == 3, "混入は3件あるべき");
    require(leaks[0] == "next_board" && leaks[1] == "opponent_hand" && leaks[2] == "zeta",
            "混入は整列して重複なしであるべき");
}

/* {
  "責務": { "test_leak_is_rejected": "生徒の入力への混入が runtime_error で拒否されることを確認する" },
  "処理": ["1: 観測可能だが教師が使った項目を生徒へ渡す", "2: runtime_error が送出されることを確認する"]
} */
void test_leak_is_rejected() {
    // 観測可能な項目でも、教師が目標の作成に使ったものは生徒へ渡せない。
    expect_throw<std::runtime_error>(
        [] {
            make_distill_sample(
                "s2", {field("board", InformationScope::observable), field("next_board", InformationScope::observable)},
                valid_target("s2", {"next_board"}));
        },
        "混入が検出されるべき");
}

/* {
  "責務": { "test_sample_validation_rejects_bad_input": "無効な sample・目標・項目が invalid_argument で拒否されることを確認する" },
  "処理": ["1: sample_id の不一致を確認する", "2: provenance の項目が教師の入力に無い場合を確認する", "3: 空の教師IDを確認する", "4: 空の項目名と重複を確認する"]
} */
void test_sample_validation_rejects_bad_input() {
    expect_throw<std::invalid_argument>(
        [] { make_distill_sample("s3", {field("board", InformationScope::observable)}, valid_target("other", {})); },
        "sample_id の不一致は拒否されるべき");
    expect_throw<std::invalid_argument>(
        [] {
            make_distill_sample("s3", {field("board", InformationScope::observable)}, valid_target("s3", {"missing"}));
        },
        "教師の入力に無い provenance は拒否されるべき");
    expect_throw<std::invalid_argument>(
        [] {
            TeacherTarget target = valid_target("s3", {});
            target.provenance.teacher_id = "";
            make_distill_sample("s3", {field("board", InformationScope::observable)}, target);
        },
        "空の教師IDは拒否されるべき");
    expect_throw<std::invalid_argument>(
        [] {
            const std::vector<FeatureField> fields{field("", InformationScope::observable)};
            validate_feature_fields(fields);
        },
        "空の項目名は拒否されるべき");
    expect_throw<std::invalid_argument>(
        [] {
            const std::vector<FeatureField> fields{field("board", InformationScope::observable),
                                                   field("board", InformationScope::privileged)};
            validate_feature_fields(fields);
        },
        "重複する項目名は拒否されるべき");
}

/* {
  "責務": { "test_target_validation": "教師の確率分布（総和・負値・NaN・空）の検査を確認する" },
  "処理": ["1: 有効な目標は通すことを確認する", "2: 総和が1でない目標を拒否する", "3: 負の値を拒否する", "4: NaN を拒否する", "5: 空の分布を拒否する"]
} */
void test_target_validation() {
    TeacherTarget target = valid_target("t", {});
    validate_teacher_target(target);

    target.probabilities = {0.5, 0.4};
    expect_throw<std::invalid_argument>([&] { validate_teacher_target(target); }, "総和が1でない目標は拒否されるべき");

    target.probabilities = {1.5, -0.5};
    expect_throw<std::invalid_argument>([&] { validate_teacher_target(target); }, "負の値は拒否されるべき");

    target.probabilities = {std::numeric_limits<double>::quiet_NaN(), 1.0};
    expect_throw<std::invalid_argument>([&] { validate_teacher_target(target); }, "NaN は拒否されるべき");

    target.probabilities = {};
    expect_throw<std::invalid_argument>([&] { validate_teacher_target(target); }, "空の分布は拒否されるべき");
}

/* {
  "責務": { "test_validate_distill_sample_direct": "外部で組んだ sample でも生徒の入力への混入が検出されることを確認する" },
  "処理": ["1: 生徒の入力に privileged の項目を直接入れた sample を作る", "2: validate_distill_sample が runtime_error を送出することを確認する"]
} */
void test_validate_distill_sample_direct() {
    DistillSample sample;
    sample.sample_id = "s4";
    sample.teacher_fields = {field("board", InformationScope::observable),
                             field("future_piece", InformationScope::privileged)};
    sample.student_fields = {field("future_piece", InformationScope::privileged)};
    sample.target = valid_target("s4", {"future_piece"});
    expect_throw<std::runtime_error>([&] { validate_distill_sample(sample); }, "外部で組んだ混入は検出されるべき");
}

/* {
  "責務": { "test_kl_loss_values": "KL の基準値、一致時の0、非負、教師が0の候補の扱いを確認する" },
  "処理": [
    "1: 一致した分布の損失が0になることを確認する",
    "2: 既知の値と比べる",
    "3: 教師が0の候補は寄与0になることを確認する",
    "4: 近い予測ほど損失が小さく、損失は非負であることを確認する"
  ]
} */
void test_kl_loss_values() {
    const std::vector<double> teacher{0.5, 0.5};
    require(std::fabs(distill_kl_loss(teacher, teacher)) < 1e-12, "一致した分布の損失は0であるべき");

    // KL((0.5,0.5) || (0.25,0.75)) = 0.5 ln 2 + 0.5 ln(2/3)
    const std::vector<double> student{0.25, 0.75};
    const double expected = 0.5 * std::log(2.0) + 0.5 * std::log(2.0 / 3.0);
    require(std::fabs(distill_kl_loss(teacher, student) - expected) < 1e-12, "既知の値と一致するべき");

    const std::vector<double> sharp_teacher{1.0, 0.0};
    const std::vector<double> uniform{0.5, 0.5};
    require(std::fabs(distill_kl_loss(sharp_teacher, uniform) - std::log(2.0)) < 1e-12,
            "教師が0の候補は寄与0であるべき");

    const std::vector<double> near{0.45, 0.55};
    const std::vector<double> far{0.1, 0.9};
    require(distill_kl_loss(teacher, near) < distill_kl_loss(teacher, far), "近い予測の損失が小さいべき");
    require(distill_kl_loss(teacher, far) >= 0.0, "損失は非負であるべき");
}

/* {
  "責務": { "test_kl_loss_rejects_invalid": "次元違い・教師が正の候補の生徒0・無効な生徒の分布を拒否することを確認する" },
  "処理": ["1: 次元違いを拒否する", "2: 教師が正の候補を生徒が0にした場合を拒否する", "3: 生徒の分布が無効なら拒否する"]
} */
void test_kl_loss_rejects_invalid() {
    const std::vector<double> teacher{0.5, 0.5};
    const std::vector<double> three{0.4, 0.3, 0.3};
    expect_throw<std::invalid_argument>([&] { distill_kl_loss(teacher, three); }, "次元違いは拒否されるべき");

    const std::vector<double> zero_student{0.0, 1.0};
    expect_throw<std::invalid_argument>([&] { distill_kl_loss(teacher, zero_student); },
                                        "教師が正の候補を生徒が0にしたら拒否されるべき");

    const std::vector<double> bad_student{0.9, 0.9};
    expect_throw<std::invalid_argument>([&] { distill_kl_loss(teacher, bad_student); },
                                        "総和が1でない生徒の分布は拒否されるべき");
}

/* {
  "責務": { "test_distill_loss_uses_target": "distill_loss が目標の分布で損失を計算することを確認する" },
  "処理": ["1: 目標と生徒の予測を作る", "2: distill_loss が distill_kl_loss と同じ値になることを確認する"]
} */
void test_distill_loss_uses_target() {
    const TeacherTarget target = valid_target("t2", {});
    const std::vector<double> student{0.4, 0.4, 0.2};
    const double direct = distill_kl_loss(target.probabilities, student);
    require(std::fabs(distill_loss(target, student) - direct) < 1e-12, "目標からの損失は直接計算と一致するべき");
}

} // namespace

int main() {
    // 各テストを順に実行し、最初の失敗で終了コードを1にする。
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"test_visible_fields_keep_order", test_visible_fields_keep_order},
        {"test_make_sample_removes_privileged", test_make_sample_removes_privileged},
        {"test_leak_detection", test_leak_detection},
        {"test_leak_is_rejected", test_leak_is_rejected},
        {"test_sample_validation_rejects_bad_input", test_sample_validation_rejects_bad_input},
        {"test_target_validation", test_target_validation},
        {"test_validate_distill_sample_direct", test_validate_distill_sample_direct},
        {"test_kl_loss_values", test_kl_loss_values},
        {"test_kl_loss_rejects_invalid", test_kl_loss_rejects_invalid},
        {"test_distill_loss_uses_target", test_distill_loss_uses_target},
    };
    try {
        for (const auto& [name, test] : tests) {
            test();
            std::cout << "ok " << name << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "失敗: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
