#include "kadoka/world_model/learning_setting.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

using kadoka::world_model::kDefaultUnrollLength;
using kadoka::world_model::LossBreakdown;
using kadoka::world_model::validate_learning_setting;

// 失敗した検査の回数。0 なら全部成功
int failures = 0;

/*
{
  "責務": { "check": "条件が偽なら失敗として記録し、メッセージを標準エラーへ出す" },
  "引数": {
    "condition": "確かめる条件",
    "message": "失敗時に出す説明"
  },
  "副作用": { "failures": "失敗のときに加算する" }
}
*/
void check(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

/*
{
  "責務": { "test_default_and_valid_setting_have_no_errors": "既定の unroll 長と正の損失は違反なしと判定されることを確かめる" }
}
*/
void test_default_and_valid_setting_have_no_errors() {
    // 既定の unroll 長は #498 の初期比較の値 5
    check(kDefaultUnrollLength == 5, "default unroll length should be 5 (#498)");
    const LossBreakdown losses{0.5, 0.25, 0.0, 1.5};
    check(validate_learning_setting(kDefaultUnrollLength, losses).empty(), "valid setting should have no errors");
}

/*
{
  "責務": { "test_unroll_must_be_positive": "unroll 長が 0 以下なら拒否し、1 は受け入れることを確かめる" }
}
*/
void test_unroll_must_be_positive() {
    const LossBreakdown losses{};
    check(validate_learning_setting(0, losses).size() == 1, "unroll 0 should be rejected");
    check(validate_learning_setting(-3, losses).size() == 1, "negative unroll should be rejected");
    check(validate_learning_setting(1, losses).empty(), "unroll 1 should be accepted");
}

/*
{
  "責務": { "test_negative_or_non_finite_loss_is_rejected": "負・NaN・無限大の損失を拒否し、0 は受け入れることを確かめる" }
}
*/
void test_negative_or_non_finite_loss_is_rejected() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    check(validate_learning_setting(5, LossBreakdown{-0.1, 0.0, 0.0, 0.0}).size() == 1,
          "negative policy loss should be rejected");
    check(validate_learning_setting(5, LossBreakdown{0.0, nan, 0.0, 0.0}).size() == 1,
          "NaN value loss should be rejected");
    check(validate_learning_setting(5, LossBreakdown{0.0, 0.0, inf, 0.0}).size() == 1,
          "infinite reward loss should be rejected");
    check(validate_learning_setting(5, LossBreakdown{0.0, 0.0, 0.0, -1.0}).size() == 1,
          "negative consistency loss should be rejected");
    check(validate_learning_setting(5, LossBreakdown{0.0, 0.0, 0.0, 0.0}).empty(), "zero losses should be accepted");
}

/*
{
  "責務": { "test_all_violations_are_reported": "全項目が不正なとき、違反を 5 件すべて報告することを確かめる" }
}
*/
void test_all_violations_are_reported() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    // unroll 長の 1 件に、4 つの損失の各 1 件を加えた計 5 件になる
    const auto errors = validate_learning_setting(0, LossBreakdown{-1.0, nan, -2.0, nan});
    check(errors.size() == 5, "a fully broken setting should report 5 violations");
}

} // namespace

int main() {
    test_default_and_valid_setting_have_no_errors();
    test_unroll_must_be_positive();
    test_negative_or_non_finite_loss_is_rejected();
    test_all_violations_are_reported();

    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "learning_setting_test passed\n";
    return EXIT_SUCCESS;
}
