#pragma once

/*
{
  "責務": {},
  "補足": ["#319 Population / Hall of Fame の永続化、generation/provenance の保存、traceable contribution の保存。復元時に式を再検査し、hash の一致を確かめる", "探索の結果（最終集団・殿堂・世代の要約・系譜）と、評価の内訳（寄与）を、版つきの tab 区切りテキストとして保存・復元する", "optimizer.hpp（探索結果）", "program_evaluator.hpp（内訳）", "dsl.hpp（式の検査と hash）"]
}
*/

#include "kadoka/evaluation_program/optimizer.hpp"
#include "kadoka/evaluation_program/program_evaluator.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// アーカイブの版（1行目に置く）
inline constexpr std::string_view kArchiveHeader = "kadoka.evaluation_program_archive.v1";

// 寄与（内訳）の版（1行目に置く）
inline constexpr std::string_view kContributionHeader = "kadoka.evaluation_program_contribution.v1";

/*
{
  "責務": {"serialize_search_archive": "探索の結果を版つきテキストにする"},
  "処理": ["版と特徴量表・DSL の版を書く", "最良・最終集団・殿堂の個体を系譜つきで書く", "世代の要約と評価回数を書く"],
  "引数": {"result": "探索の結果", "library": "特徴量の表（版の確認に使う）"},
  "戻り値": {"text": "LF 区切りのテキスト（末尾の改行つき）"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string serialize_search_archive(const SearchResult& result, const FeatureLibrary& library);

/*
{
  "責務": {"deserialize_search_archive": "テキストから探索の結果を復元し、式を再検査する"},
  "処理": ["版を確かめる", "各個体の式を parse_program で検査し、hash と正準テキストが一致するか確かめる", "適応度が有限値か確かめる", "行の形式を確かめる"],
  "引数": {"text": "保存されたテキスト", "library": "特徴量の表", "limits": "式の上限"},
  "戻り値": {"result": "復元した結果"},
  "副作用": {},
  "エラー": {},
  "補足": ["形式・版・hash の不一致は std::invalid_argument"]
}
*/
[[nodiscard]] SearchResult deserialize_search_archive(std::string_view text, const FeatureLibrary& library,
                                                      const ProgramLimits& limits);

/*
{
  "責務": {"ContributionRecord": "1局面の評価の内訳（式の identity・局面・評価値・節点ごとの記録）"},
  "フィールド": {"program_hash": "式の identity", "sfen": "局面", "score": "探索へ渡した評価値", "entries": "節点ごとの経路・演算・値"}
}
*/
struct ContributionRecord {
    std::string program_hash;
    std::string sfen;
    int score = 0;
    std::vector<TraceEntry> entries;
};

/*
{
  "責務": {"make_contribution_record": "評価器で局面の内訳を記録する"},
  "処理": ["評価器の内訳を求める", "hash と局面と評価値と節点の記録をまとめる"],
  "引数": {"evaluator": "検査済みの評価器", "position": "局面（変更しない）"},
  "戻り値": {"record": "内訳の記録"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] ContributionRecord make_contribution_record(const ProgramEvaluator& evaluator,
                                                          const shogi::Position& position);

/*
{
  "責務": {"serialize_contributions": "内訳の記録の列を版つきテキストにする"},
  "引数": {"records": "記録の列"},
  "戻り値": {"text": "LF 区切りのテキスト"},
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string serialize_contributions(const std::vector<ContributionRecord>& records);

/*
{
  "責務": {"deserialize_contributions": "版つきテキストから内訳の記録の列を復元する"},
  "処理": ["版を確かめる", "R 行（記録の始まり）と E 行（節点）を読む", "列数と数値を確かめる"],
  "引数": {"text": "保存されたテキスト"},
  "戻り値": {"records": "復元した記録の列"},
  "副作用": {},
  "エラー": {},
  "補足": ["形式の不正は std::invalid_argument"]
}
*/
[[nodiscard]] std::vector<ContributionRecord> deserialize_contributions(std::string_view text);

/*
{
  "責務": {"save_text_file": "テキストを UTF-8 のファイルへ書く（既存は置き換える）"},
  "引数": {"path": "保存先", "text": "内容"},
  "戻り値": {},
  "副作用": {},
  "エラー": {},
  "補足": ["ファイルを書く", "書けなければ std::runtime_error"]
}
*/
void save_text_file(const std::string& path, const std::string& text);

/*
{
  "責務": {"load_text_file": "ファイルの内容を読む"},
  "引数": {"path": "読む先"},
  "戻り値": {"text": "内容"},
  "副作用": {},
  "エラー": {},
  "補足": ["読めなければ std::runtime_error"]
}
*/
[[nodiscard]] std::string load_text_file(const std::string& path);

} // namespace kadoka::evaluation_program
