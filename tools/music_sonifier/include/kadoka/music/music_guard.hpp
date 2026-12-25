#pragma once

/*
{
  "責務": {
    "music_guard": "音列の退化（同音の長い反復、音の種類の偏り、同じ3音の並びへの偏り）を規則で検出する純粋な関数を提供する"
  },
  "依存": ["kadoka/music/sonifier.hpp"],
  "補足": [
    "評価器の穴を突いた退化への対策の一部。学習型の検知、held-out 評価器、対局評価との接続は含まない（#362 の依存先）",
    "割合は千分率（0〜1000）の整数で表し、同じ音列なら必ず同じ結果になる",
    "しきい値の既定値は #362 で実測後に確定する。確定までは既定値として扱う"
  ]
}
*/

#include "kadoka/music/sonifier.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace kadoka::music {

/*
{
  "責務": { "DegeneracyConfig": "退化を判定するしきい値を表す" },
  "フィールド": {
    "max_same_pitch_run": "同じ音が続いてよい最大数。これを超えると反復として検出する（既定値は #362）",
    "min_notes_for_diversity": "音の種類の偏りを判定し始める音の数（既定値は #362）",
    "min_distinct_pitches": "音の種類の下限。これ未満なら偏りとする（既定値は #362）",
    "max_trigram_share_permille": "同じ3音の並びが全体に占めてよい割合（千分率）。超えると偏りとする（既定値は #362）"
  },
  "補足": ["max_same_pitch_run は 2 以上、min_distinct_pitches は 1 以上、割合は 1〜1000 でなければならない"]
}
*/
struct DegeneracyConfig {
    int max_same_pitch_run = 4;              // #362 既定値は実測後に確定する
    std::size_t min_notes_for_diversity = 8; // #362 既定値は実測後に確定する
    int min_distinct_pitches = 3;            // #362 既定値は実測後に確定する
    int max_trigram_share_permille = 500;    // #362 既定値は実測後に確定する
};

/*
{
  "責務": { "DegeneracyReport": "退化の検査結果（集計値と検出理由）を表す" },
  "フィールド": {
    "note_count": "検査した音の数",
    "longest_same_pitch_run": "同じ音が続いた最長の数",
    "distinct_pitches": "使われた音高の種類の数",
    "top_trigram_share_permille": "最も多い3音の並びが全体に占める千分率。3音の並びが無い時は 0",
    "reasons": "検出された理由の一覧（日本語）。空なら退化なし",
    "flagged": "1つでも理由があれば真"
  },
  "補足": ["同音だけの並びも3音の並びとして数える（退化の検出のため）"]
}
*/
struct DegeneracyReport {
    std::size_t note_count = 0;
    int longest_same_pitch_run = 0;
    std::size_t distinct_pitches = 0;
    int top_trigram_share_permille = 0;
    std::vector<std::string> reasons;
    bool flagged = false;
};

/*
{
  "責務": { "validate_degeneracy_config": "退化の判定しきい値が妥当かを検査する" },
  "処理": [
    "1: max_same_pitch_run が 2 以上か確認する",
    "2: min_distinct_pitches が 1 以上か確認する",
    "3: max_trigram_share_permille が 1〜1000 か確認する"
  ],
  "引数": ["config: 検査する設定"],
  "戻り値": ["std::nullopt: 妥当。文字列: 拒否理由"],
  "副作用": ["なし"],
  "エラー": ["例外は投げない。拒否理由を戻り値で返す"],
  "補足": ["detect_degeneracy は、妥当でない設定を std::invalid_argument で拒否する"]
}
*/
std::optional<std::string> validate_degeneracy_config(const DegeneracyConfig& config);

/*
{
  "責務": { "detect_degeneracy": "音列の退化を規則で検出する" },
  "処理": [
    "1: 設定を検査し、不正なら std::invalid_argument を投げる",
    "2: 同じ音高が続く最長の数と、使われた音高の種類を数える",
    "3: 連続する3音の並びの出現を数え、最も多い並びの千分率を求める",
    "4: 反復・音の種類の偏り・3音の並びの偏りを、しきい値と比べて理由に加える"
  ],
  "引数": [
    "notes: 手数の順に並んだ音列",
    "config: 判定のしきい値"
  ],
  "戻り値": ["DegeneracyReport: 集計値と検出理由"],
  "副作用": ["なし"],
  "エラー": ["設定が妥当でない時は std::invalid_argument を投げる"],
  "補足": ["空の音列は退化なしとする（集計値は 0）"]
}
*/
DegeneracyReport detect_degeneracy(std::span<const MusicNote> notes, const DegeneracyConfig& config);

} // namespace kadoka::music
