#pragma once

#include "kadoka/court/court.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::court {

/*
{
  "責務": { "case_to_json": "Case Record を改行を含まないJSON1件へ直列化する" },
  "引数": { "record": "直列化する記録" },
  "戻り値": { "json": "schema kadoka.court.case.v1 のJSON" },
  "エラー": { "std::invalid_argument": "定義外の列挙値" }
}
*/
[[nodiscard]] std::string case_to_json(const CaseRecord& record);

/*
{
  "責務": { "case_from_json": "case_to_json の出力から Case Record を復元する" },
  "引数": { "text": "JSON1件" },
  "戻り値": { "record": "復元した記録" },
  "エラー": { "std::runtime_error": "JSONの構文、schema、項目、列挙値が不正" }
}
*/
[[nodiscard]] CaseRecord case_from_json(std::string_view text);

/*
{
  "責務": { "append_case": "Case Record を JSON Lines ファイルへ追記する" },
  "引数": { "path": "保存先", "record": "追記する記録" },
  "戻り値": {},
  "副作用": { "path": "1行追記する" },
  "エラー": { "std::runtime_error": "書き込みに失敗した" }
}
*/
void append_case(const std::string& path, const CaseRecord& record);

/*
{
  "責務": { "load_cases": "JSON Lines ファイルから全 Case Record を読む" },
  "引数": { "path": "読み込み元" },
  "戻り値": { "records": "追記順の記録。空行は無視する" },
  "エラー": { "std::runtime_error": "開けない、または行が不正" }
}
*/
[[nodiscard]] std::vector<CaseRecord> load_cases(const std::string& path);

/*
{
  "責務": { "court_report_json": "#323 の可視化に渡す審理の集計と時系列をJSONで作る" },
  "処理": [
    "1: 判決の漏斗、差戻し理由、審理回数、上訴、計算量を集計する",
    "2: 役割の版の組ごとの対戦成績と、局面ごとの反対尋問の時系列を並べる"
  ],
  "引数": { "records": "集計する記録" },
  "戻り値": { "json": "schema kadoka.court.report.v1 のJSON" },
  "補足": ["画面は持たない。#323 の GUI がこのJSONを読む"]
}
*/
[[nodiscard]] std::string court_report_json(const std::vector<CaseRecord>& records);

} /* namespace kadoka::court */
