#include "kadoka/fuzzy/rule_audit.hpp"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

namespace fz = kadoka::fuzzy;

// {
//   責務: [expect: 失敗した契約検証を位置と共にテスト失敗へ変換する],
//   引数: [condition: 成立を期待する条件] [message: 失敗理由],
//   処理: [1: 条件が偽なら例外を送出する],
//   戻り値: [なし]
// }
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// {
//   責務: [make_case: 規則ID・状態の組から推論結果を1件作る],
//   引数: [trace: 規則IDと状態の列] [reason: fallback理由],
//   戻り値: [推論結果],
//   処理: [1: trace を設定する] [2: fallback理由を設定する]
// }
fz::InferenceResult make_case(const std::vector<fz::RuleTrace>& trace, fz::FallbackReason reason) {
    fz::InferenceResult result;
    result.trace = trace;
    result.reason = reason;
    return result;
}

// {
//   責務: [test_empty_audit: 空の結果を監査すると件数0・割合は未定義になることを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 空の列を監査する] [2: 件数0、規則なし、割合が nullopt であることを確かめる]
// }
void test_empty_audit() {
    const auto audit = fz::audit_rules({}, 1);
    expect(audit.total_cases == 0 && audit.uncovered_cases == 0 && audit.fallback_cases == 0,
           "empty audit must count nothing");
    expect(audit.rules.empty(), "empty audit must have no rules");
    expect(!fz::uncovered_ratio(audit).has_value(), "uncovered ratio must be undefined for zero cases");
    expect(!fz::fallback_ratio(audit).has_value(), "fallback ratio must be undefined for zero cases");
}

// {
//   責務: [test_counts_and_ratios: 発火・欠損・非発火の件数、未被覆とfallbackの局面数と割合を検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 3局面の trace を作る] [2: 未被覆1局面・fallback1局面を数える] [3: 規則ごとの件数と割合を確かめる]
// }
void test_counts_and_ratios() {
    const std::vector<fz::InferenceResult> cases = {
        make_case({{"a", fz::RuleStatus::Fired, 0.5}, {"b", fz::RuleStatus::NotFired, 0.0}}, fz::FallbackReason::None),
        make_case({{"a", fz::RuleStatus::NotFired, 0.0}, {"b", fz::RuleStatus::MissingInput, 0.0}},
                  fz::FallbackReason::NoRuleFired),
        make_case({{"a", fz::RuleStatus::Fired, 0.25}, {"b", fz::RuleStatus::Fired, 0.75}}, fz::FallbackReason::None),
    };
    const auto audit = fz::audit_rules(cases, 2);
    expect(audit.total_cases == 3, "total cases must be 3");
    expect(audit.uncovered_cases == 1, "exactly one case must be uncovered");
    expect(audit.fallback_cases == 1, "exactly one case must fall back");
    expect(audit.rules.size() == 2, "two rules must be audited");
    expect(audit.rules[0].id == "a" && audit.rules[1].id == "b", "rules must keep first-appearance order");
    expect(audit.rules[0].fired == 2 && audit.rules[0].not_fired == 1 && audit.rules[0].missing_input == 0,
           "counts of rule a must match");
    expect(audit.rules[1].fired == 1 && audit.rules[1].not_fired == 1 && audit.rules[1].missing_input == 1,
           "counts of rule b must match");

    const auto uncovered = fz::uncovered_ratio(audit);
    const auto fallback = fz::fallback_ratio(audit);
    expect(uncovered.has_value() && *uncovered > 1.0 / 3.0 - 1e-12 && *uncovered < 1.0 / 3.0 + 1e-12,
           "uncovered ratio must be 1/3");
    expect(fallback.has_value() && *fallback > 1.0 / 3.0 - 1e-12 && *fallback < 1.0 / 3.0 + 1e-12,
           "fallback ratio must be 1/3");
}

// {
//   責務: [test_low_support_threshold: min_support 未満の規則だけが low_support になることを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 発火2回の規則と1回の規則を作る] [2: min_support 2 で監査する] [3: 1回の規則だけ低支持と判定されることを確かめる] [4: min_support 0 では低支持が無いことを確かめる]
// }
void test_low_support_threshold() {
    const std::vector<fz::InferenceResult> cases = {
        make_case({{"often", fz::RuleStatus::Fired, 0.5}, {"rare", fz::RuleStatus::NotFired, 0.0}},
                  fz::FallbackReason::None),
        make_case({{"often", fz::RuleStatus::Fired, 0.5}, {"rare", fz::RuleStatus::Fired, 0.5}},
                  fz::FallbackReason::None),
    };
    const auto audit = fz::audit_rules(cases, 2);
    expect(!audit.rules[0].low_support, "rule fired twice must not be low support when min_support is 2");
    expect(audit.rules[1].low_support, "rule fired once must be low support when min_support is 2");

    const auto no_threshold = fz::audit_rules(cases, 0);
    for (const auto& count : no_threshold.rules) {
        expect(!count.low_support, "min_support 0 must never mark low support");
    }
}

// {
//   責務: [test_no_fired_rule_is_uncovered: 規則が1つも無い trace を未被覆と数えることを検証する],
//   引数: なし,
//   戻り値: [なし],
//   処理: [1: 規則が無い結果を監査する] [2: 未被覆1件、規則0件であることを確かめる]
// }
void test_no_fired_rule_is_uncovered() {
    const auto audit = fz::audit_rules({make_case({}, fz::FallbackReason::None)}, 1);
    expect(audit.total_cases == 1 && audit.uncovered_cases == 1, "trace without rules must be uncovered");
    expect(audit.rules.empty(), "trace without rules must not create rule counts");
}

} // namespace

int main() {
    try {
        test_empty_audit();
        test_counts_and_ratios();
        test_low_support_threshold();
        test_no_fired_rule_is_uncovered();
    } catch (const std::exception& error) {
        std::cerr << "fuzzy_rule_audit_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fuzzy_rule_audit_test passed\n";
    return 0;
}
