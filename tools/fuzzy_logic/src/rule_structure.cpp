#include "kadoka/fuzzy/rule_structure.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace kadoka::fuzzy {

namespace {

// {
//   責務: [AntecedentKey: 前件の集合を比較用の整列済み・重複なしの (入力番号, 集合番号) の列で表す],
//   処理: [1: 前件を (input_index, set_index) の組にする] [2: 整列して重複を除く]
// }
using AntecedentKey = std::vector<std::pair<std::size_t, std::size_t>>;

// {
//   責務: [ConsequentKey: 後件を (output_set, constant_output) の組で表す],
//   補足: ["Mamdani型は output_set、Sugeno型は constant_output を使う。両方を比べる"]
// }
using ConsequentKey = std::pair<std::size_t, double>;

// {
//   責務: [make_antecedent_key: 規則の前件を順序と重複に依らない比較用の形にする],
//   引数: [rule: 対象の規則],
//   戻り値: [整列済み・重複なしの前件の列],
//   処理: [1: 前件を組の列に写す] [2: 整列して重複を除く],
//   副作用: [なし],
//   エラー: [なし]
// }
AntecedentKey make_antecedent_key(const Rule& rule) {
    AntecedentKey key;
    key.reserve(rule.antecedents.size());
    for (const RuleAntecedent& antecedent : rule.antecedents) {
        key.emplace_back(antecedent.input_index, antecedent.set_index);
    }
    // 同じ前件が複数あっても所属度の min は変わらないため、重複を除いて比べる
    std::sort(key.begin(), key.end());
    key.erase(std::unique(key.begin(), key.end()), key.end());
    return key;
}

} // namespace

// {
//   責務: [inspect_rule_structure: 規則集合の全ての組を調べ、前件の集合と後件が一致する重複、前件の集合が一致し後件が異なる競合候補を求める],
//   引数: [rules: 検査する規則の集合],
//   戻り値: [規則数と指摘の一覧を持つ報告],
//   処理: [1: 各規則の前件と後件を比較用の形にする] [2: 添字 i < j の組ごとに前件の集合を比べる] [3: 前件が一致し後件も一致すれば Duplicate を追加する] [4: 前件が一致し後件が異なれば SameAntecedentConflict を追加する] [5: 添字の順（i, j の辞書順）に並んだ指摘を返す],
//   副作用: [なし],
//   エラー: [なし]
// }
RuleStructureReport inspect_rule_structure(const std::vector<Rule>& rules) {
    RuleStructureReport report;
    report.rule_count = rules.size();

    // 各規則の比較用の形を先に作り、組の比較で作り直さないようにする
    std::vector<AntecedentKey> antecedent_keys;
    std::vector<ConsequentKey> consequent_keys;
    antecedent_keys.reserve(rules.size());
    consequent_keys.reserve(rules.size());
    for (const Rule& rule : rules) {
        antecedent_keys.push_back(make_antecedent_key(rule));
        consequent_keys.emplace_back(rule.output_set, rule.constant_output);
    }

    // 添字の組を辞書順（i が先、次に j）に走査して指摘の並びを決める
    for (std::size_t i = 0; i < rules.size(); ++i) {
        for (std::size_t j = i + 1; j < rules.size(); ++j) {
            // 前件の集合が違えば、この組は重複にも競合候補にもならない
            if (antecedent_keys[i] != antecedent_keys[j]) {
                continue;
            }
            RuleIssue issue;
            issue.first_index = i;
            issue.second_index = j;
            issue.first_id = rules[i].id;
            issue.second_id = rules[j].id;
            // 後件が一致すれば重複、異なれば競合候補。NaN の定数後件は一致しない扱いになる
            issue.kind = (consequent_keys[i] == consequent_keys[j]) ? RuleIssueKind::Duplicate
                                                                    : RuleIssueKind::SameAntecedentConflict;
            report.issues.push_back(std::move(issue));
        }
    }
    return report;
}

} // namespace kadoka::fuzzy
