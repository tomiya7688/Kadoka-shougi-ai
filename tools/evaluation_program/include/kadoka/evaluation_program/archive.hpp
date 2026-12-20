#pragma once

/*
{
  "責務": {
    "archive": "探索結果のアーカイブ: 集団・殿堂・世代の要約・系譜を、タブ区切りのテキストで保存し、読込時に式の hash を再計算して検査する"
  },
  "補足": [
    "依存: [optimizer.hpp（探索結果）] [dsl.hpp（式の読込と hash）]"
  ]
}
*/

#include "kadoka/evaluation_program/optimizer.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::evaluation_program {

// アーカイブの形式の版。先頭行に書く。
inline constexpr std::string_view kArchiveFormatVersion = "evaluation_program_archive_v1";

/*
{
  "責務": {
    "ArchiveEntry": "アーカイブに保存された1個体（区分・世代・適応度・hash・系譜・式）を保持する"
  },
  "フィールド": {
    "section": "population か hall_of_fame",
    "generation": "生まれた世代",
    "fitness": "適応度",
    "hash": "式の hash",
    "kind": "変異の種類",
    "parent_hash": "親の hash（無ければ空）",
    "second_parent_hash": "交叉の相手の hash（無ければ空）",
    "program": "式"
  }
}
*/
struct ArchiveEntry {
    std::string section{};
    int generation = 0;
    double fitness = 0.0;
    std::string hash{};
    MutationKind kind = MutationKind::Generation;
    std::string parent_hash{};
    std::string second_parent_hash{};
    Node program{};
};

/*
{
  "責務": {
    "LoadedArchive": "読み込んだアーカイブ（個体と世代の要約）を保持する"
  },
  "フィールド": {
    "entries": "個体の列",
    "generations": "世代の要約の列"
  }
}
*/
struct LoadedArchive {
    std::vector<ArchiveEntry> entries{};
    std::vector<GenerationSummary> generations{};
};

/*
{
  "責務": {
    "serialize_archive": "探索結果をアーカイブのテキストにする"
  },
  "処理": [
    "1: 版の行を書く",
    "2: 世代の要約を書く",
    "3: 集団と殿堂の個体を系譜つきで書く"
  ],
  "引数": {
    "outcome": "探索結果"
  },
  "戻り値": {
    "text": "アーカイブのテキスト"
  },
  "副作用": {},
  "エラー": {}
}
*/
[[nodiscard]] std::string serialize_archive(const SearchOutcome& outcome);

/*
{
  "責務": {
    "parse_archive": "アーカイブのテキストを読み込み、版・式・hash を検査する"
  },
  "処理": [
    "1: 版の行を確かめる",
    "2: 各行を区切って読む",
    "3: 式を読み、正準形が一致することを確かめる",
    "4: hash を再計算して一致を確かめる",
    "5: 式の検査を通すことを確かめる"
  ],
  "引数": {
    "text": "アーカイブのテキスト"
  },
  "戻り値": {
    "loaded": "読み込んだ結果"
  },
  "副作用": {},
  "エラー": {
    "std::invalid_argument": "形式・版・式・hash が不正なら"
  }
}
*/
[[nodiscard]] LoadedArchive parse_archive(std::string_view text);

} // namespace kadoka::evaluation_program
