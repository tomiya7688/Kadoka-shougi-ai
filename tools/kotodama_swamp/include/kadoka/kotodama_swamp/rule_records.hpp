#pragma once

#include "kadoka/kotodama_swamp/learning.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::kotodama {

/*
{
  "責務": "rule_records_to_json: 規則記録の列を、版管理用の JSON 文書(1記録1行)にする",
  "処理": "規則は rule_to_text の DSL 文字列で保存する。形式名 kotodama-rule-records-v1 を先頭に持つ",
  "引数": { "records": "規則記録の列" },
  "戻り値": "JSON 文字列。末尾に改行は付けない",
  "補足": "parse 側と往復すると、規則・由来・適用範囲・採否理由・版がすべて保たれる"
}
*/
[[nodiscard]] std::string rule_records_to_json(const std::vector<RuleRecord>& records);

/*
{
  "責務": "rule_records_from_json: JSON 文書から規則記録の列を復元する",
  "処理": "形式名を確かめ、各記録の rule を parse_rules で1規則に戻す。規則が1件でなければ不正とする",
  "引数": { "text": "rule_records_to_json の出力" },
  "戻り値": "規則記録の列",
  "エラー": "JSON が不正、形式名が違う、キーが無い、規則が1件でない場合は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<RuleRecord> rule_records_from_json(std::string_view text);

/*
{
  "責務": "save_rule_records: 規則記録をファイルへ atomic に保存する",
  "処理": "同じ場所の一時ファイルへ書き、フラッシュ後に rename で置き換える。途中で失敗した時は既存のファイルを壊さない",
  "引数": { "path": "保存先のパス", "records": "規則記録の列" },
  "副作用": "ファイルを作成・置換する。一時ファイルは失敗時に削除する",
  "エラー": "書込みや rename に失敗した時は std::runtime_error"
}
*/
void save_rule_records(const std::string& path, const std::vector<RuleRecord>& records);

/*
{
  "責務": "load_rule_records: 保存された規則記録のファイルを読む",
  "引数": { "path": "ファイルのパス" },
  "戻り値": "規則記録の列",
  "エラー": "読めない時は std::runtime_error。内容が不正な時は rule_records_from_json と同じ std::invalid_argument"
}
*/
[[nodiscard]] std::vector<RuleRecord> load_rule_records(const std::string& path);

} // namespace kadoka::shogi::kotodama
