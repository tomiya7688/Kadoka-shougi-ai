#pragma once

/*
{
  "責務": "星屑の標本箱（SpecimenArchive）をJSON文字列へ保存し、JSON文字列から復元する",
  "依存": ["kadoka/stardust/specimen_archive.hpp", "kadoka/json/json_document.hpp"],
  "補足": [
    "保存形式は doc/ai/STARDUST_SPECIMEN_QD_V1.md の「保存形式（JSON）」に従う（#556）",
    "区画の並びは区画番号の順（36要素）で、空の区画は null にする（#556）"
  ]
}
*/

#include "kadoka/stardust/specimen_archive.hpp"

#include <string>
#include <string_view>

namespace kadoka::stardust {

/*
{
  "責務": "archive_to_json: 標本箱の全区画を、決まった順序のJSON文字列にする",
  "処理": [
    "1: format と version（1）を書く",
    "2: 区画番号の順に cells を書く（空の区画は null）",
    "3: 各標本の id・params・total・by_opponent を書く（by_opponent は識別子の順）"
  ],
  "引数": { "archive": "保存する標本箱" },
  "戻り値": { "text": "JSON文字列（同じ内容なら同じ文字列になる）" },
  "副作用": "なし",
  "エラー": "なし"
}
*/
[[nodiscard]] std::string archive_to_json(const SpecimenArchive& archive);

/*
{
  "責務": "archive_from_json: archive_to_json が作った JSON 文字列から標本箱を復元する",
  "処理": [
    "1: JSON として解析する（構文の誤り・重複キーは拒否する）",
    "2: format・version・cells の個数（36）を確かめる",
    "3: 各標本の id（空でない）・params（範囲内）・記録（非負の整数）を確かめる",
    "4: 区画番号の順に、空の箱へ offer で入れる"
  ],
  "引数": { "text": "JSON文字列" },
  "戻り値": { "archive": "復元した標本箱（digest_source が保存前と一致する）" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "JSON の構文・形式・値の範囲が正しくない時（JSON の解析誤りも含む）"
  }
}
*/
[[nodiscard]] SpecimenArchive archive_from_json(std::string_view text);

} // namespace kadoka::stardust
