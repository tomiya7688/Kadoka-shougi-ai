#pragma once

// {
//   責務: [規則構造の検査: 規則集合の中の重複（前件と後件が同じ規則）と、同一前件で後件が異なる競合候補を検出する純粋関数を提供する。長老ピヨルの規則集合の保守（#440）に用いる],
//   依存: [kadoka/fuzzy/fuzzy_logic.hpp, 標準ライブラリ]
// }

#include "kadoka/fuzzy/fuzzy_logic.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::fuzzy {

/*
{
  "責務": { "RuleIssueKind": "規則集合の構造上の指摘の種類を表す" },
  "値": {
    "Duplicate": "前件の集合と後件が一致する規則の組（重みの違いは無視する）",
    "SameAntecedentConflict": "前件の集合が一致し、後件が異なる規則の組。矛盾かどうかは判定せず、候補として報告する"
  },
  "補足": ["矛盾の厳密な定義は仕様不足のため未定（#440）。本値は候補の指摘であり、採否は呼び出し側が決める"]
}
*/
enum class RuleIssueKind : std::uint8_t {
    Duplicate,
    SameAntecedentConflict,
};

/*
{
  "責務": { "RuleIssue": "規則の組に対する1件の構造上の指摘を保持する" },
  "フィールド": {
    "kind": "指摘の種類",
    "first_index": "組の先に現れる規則の、規則集合内の添字",
    "second_index": "組の後に現れる規則の、規則集合内の添字（first_index より大きい）",
    "first_id": "first_index の規則ID",
    "second_id": "second_index の規則ID"
  },
  "副作用": "なし"
}
*/
struct RuleIssue {
    RuleIssueKind kind = RuleIssueKind::Duplicate;
    std::size_t first_index = 0;
    std::size_t second_index = 0;
    std::string first_id;
    std::string second_id;
};

/*
{
  "責務": { "RuleStructureReport": "規則集合の構造検査の結果を保持する" },
  "フィールド": {
    "rule_count": "検査した規則の数",
    "issues": "指摘の一覧。添字の組 (first_index, second_index) の辞書順に並ぶ"
  },
  "副作用": "なし"
}
*/
struct RuleStructureReport {
    std::size_t rule_count = 0;
    std::vector<RuleIssue> issues;
};

// {
//   責務: [inspect_rule_structure: 規則集合の全ての組を調べ、前件の集合と後件が一致する重複、前件の集合が一致し後件が異なる競合候補を求める],
//   引数: [rules: 検査する規則の集合（validate_rules を通過している前提。未検証でも比較は行う）],
//   戻り値: [規則数と指摘の一覧を持つ報告。規則が0件や1件なら指摘は空],
//   処理: [1: 各規則の前件を (入力番号, 集合番号) の並びに正規化し、重複を除いて整列する] [2: 後件を (output_set, constant_output) で表す] [3: 添字 i < j の組ごとに前件の集合を比べる] [4: 前件が一致し後件も一致すれば Duplicate、後件が異なれば SameAntecedentConflict を追加する] [5: 添字の組の順に指摘を並べて返す],
//   副作用: [なし],
//   エラー: [なし。constant_output が NaN の場合は後件が一致しないと扱うため、Duplicate にはならない（有限性は validate_rules の検査が前提で、この関数では検査しない）]
// }
RuleStructureReport inspect_rule_structure(const std::vector<Rule>& rules);

} // namespace kadoka::fuzzy
