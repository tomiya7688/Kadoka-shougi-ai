#include "kadoka/fuzzy/rule_structure.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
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
//   責務: [make_rule: 前件の (入力番号, 集合番号) の列と後件から規則を1件作る],
//   引数: [id: 規則ID] [antecedents: 前件の組の列] [output_set: Mamdani型の後件番号] [weight: 重み],
//   戻り値: [規則],
//   処理: [1: 前件を RuleAntecedent に写す] [2: 後件と重みを設定する],
//   副作用: [なし],
//   エラー: [なし]
// }
fz::Rule make_rule(const std::string& id, const std::vector<std::pair<std::size_t, std::size_t>>& antecedents,
                   std::size_t output_set, double weight = 1.0) {
    fz::Rule rule;
    rule.id = id;
    for (const auto& [input_index, set_index] : antecedents) {
        rule.antecedents.push_back(fz::RuleAntecedent{input_index, set_index});
    }
    rule.output_set = output_set;
    rule.weight = weight;
    return rule;
}

// {
//   責務: [test_empty_and_single: 規則が0件や1件では指摘が出ないことを確かめる],
//   処理: [1: 空の集合を検査する] [2: 1件の規則を検査する],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_empty_and_single() {
    const fz::RuleStructureReport empty = fz::inspect_rule_structure({});
    expect(empty.rule_count == 0 && empty.issues.empty(), "empty rule set must have no issues");

    const fz::RuleStructureReport single = fz::inspect_rule_structure({make_rule("a", {{0, 0}}, 0)});
    expect(single.rule_count == 1 && single.issues.empty(), "single rule must have no issues");
}

// {
//   責務: [test_distinct_rules_have_no_issue: 前件の集合が異なる規則同士は指摘されないことを確かめる],
//   処理: [1: 前件の集合が異なる2規則を検査する] [2: 指摘が空であることを確かめる],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_distinct_rules_have_no_issue() {
    const fz::RuleStructureReport report = fz::inspect_rule_structure(
        {make_rule("a", {{0, 0}}, 0), make_rule("b", {{0, 1}}, 0), make_rule("c", {{0, 0}, {1, 0}}, 0)});
    expect(report.rule_count == 3, "rule_count must be 3");
    expect(report.issues.empty(), "different antecedent sets must not be reported");
}

// {
//   責務: [test_duplicate_ignores_order_and_weight: 前件の順序と重複、重みの違いに依らず重複が検出されることを確かめる],
//   処理: [1: 前件の順序を入れ替え、同じ前件を重ねた規則と重みの違う規則を作る] [2: Duplicate が1件、添字と IDが正しいことを確かめる],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_duplicate_ignores_order_and_weight() {
    const fz::RuleStructureReport report = fz::inspect_rule_structure({
        make_rule("x", {{0, 0}, {1, 2}}, 3, 1.0),
        make_rule("y", {{1, 2}, {0, 0}, {1, 2}}, 3, 0.5),
    });
    expect(report.issues.size() == 1, "same antecedent set and consequent must give one issue");
    const fz::RuleIssue& issue = report.issues.front();
    expect(issue.kind == fz::RuleIssueKind::Duplicate, "kind must be Duplicate");
    expect(issue.first_index == 0 && issue.second_index == 1, "indices must be (0, 1)");
    expect(issue.first_id == "x" && issue.second_id == "y", "ids must be x and y");
}

// {
//   責務: [test_same_antecedent_conflict: 前件が同じで後件が異なる規則が競合候補として報告されることを確かめる],
//   処理: [1: 前件が同じで後件番号が違う規則を作る] [2: SameAntecedentConflict が報告されることを確かめる] [3: Sugeno型の定数後件だけが違う場合も競合候補になることを確かめる],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_same_antecedent_conflict() {
    const fz::RuleStructureReport report =
        fz::inspect_rule_structure({make_rule("p", {{0, 0}}, 0), make_rule("q", {{0, 0}}, 1)});
    expect(report.issues.size() == 1, "different output sets must give one conflict");
    expect(report.issues.front().kind == fz::RuleIssueKind::SameAntecedentConflict, "kind must be conflict");

    fz::Rule sugeno_a = make_rule("s1", {{2, 1}}, 0);
    fz::Rule sugeno_b = make_rule("s2", {{2, 1}}, 0);
    sugeno_a.constant_output = 0.25;
    sugeno_b.constant_output = 0.75;
    const fz::RuleStructureReport sugeno = fz::inspect_rule_structure({sugeno_a, sugeno_b});
    expect(sugeno.issues.size() == 1 && sugeno.issues.front().kind == fz::RuleIssueKind::SameAntecedentConflict,
           "different constant outputs must give one conflict");
}

// {
//   責務: [test_nan_constant_is_not_duplicate: NaN の定数後件が重複と判定されないことを確かめる],
//   処理: [1: 前件が同じで定数後件が NaN の2規則を作る] [2: Duplicate にならず競合候補として報告されることを確かめる],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_nan_constant_is_not_duplicate() {
    fz::Rule a = make_rule("n1", {{0, 0}}, 0);
    fz::Rule b = make_rule("n2", {{0, 0}}, 0);
    a.constant_output = std::nan("");
    b.constant_output = std::nan("");
    const fz::RuleStructureReport report = fz::inspect_rule_structure({a, b});
    expect(report.issues.size() == 1, "NaN constants must be reported once");
    expect(report.issues.front().kind == fz::RuleIssueKind::SameAntecedentConflict,
           "NaN constants must not be Duplicate");
}

// {
//   責務: [test_issue_order: 複数の指摘が添字の組の辞書順に並ぶことを確かめる],
//   処理: [1: 3規則のうち (0,2) と (0,1) が指摘される集合を作る] [2: (0,1) が先に並ぶことを確かめる],
//   副作用: [なし],
//   エラー: [テスト失敗時に例外を送出する]
// }
void test_issue_order() {
    const fz::RuleStructureReport report = fz::inspect_rule_structure({
        make_rule("r0", {{5, 0}}, 0),
        make_rule("r1", {{5, 0}}, 0),
        make_rule("r2", {{5, 0}}, 0),
    });
    expect(report.issues.size() == 3, "three identical rules must give three pairs");
    expect(report.issues[0].first_index == 0 && report.issues[0].second_index == 1, "first pair must be (0,1)");
    expect(report.issues[1].first_index == 0 && report.issues[1].second_index == 2, "second pair must be (0,2)");
    expect(report.issues[2].first_index == 1 && report.issues[2].second_index == 2, "third pair must be (1,2)");
}

} // namespace

int main() {
    try {
        test_empty_and_single();
        test_distinct_rules_have_no_issue();
        test_duplicate_ignores_order_and_weight();
        test_same_antecedent_conflict();
        test_nan_constant_is_not_duplicate();
        test_issue_order();
    } catch (const std::exception& error) {
        std::cerr << "fuzzy_rule_structure_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "fuzzy_rule_structure_test passed\n";
    return 0;
}
