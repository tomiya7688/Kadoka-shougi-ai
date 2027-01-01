#pragma once

#include "kadoka/league/map_elites_archive.hpp"

#include <string>

namespace kadoka::league {

/*
{
  "責務": {
    "encode_map_elites_snapshot": "archive の軸構成と elite を、版付きの text 形式（v1）へ書き出す"
  },
  "引数": {
    "archive": "書き出す MapElitesArchive"
  },
  "戻り値": {
    "text": "v1 形式の文字列。行区切りは LF、末尾は end 行と改行"
  },
  "処理": [
    "ヘッダ行 kadoka-map-elites-archive v1 を書く",
    "軸を構成の順に axis 行で書く",
    "elite をセル番号の順に elite 行で書く（rating と descriptor は 17 桁で書き、読込時に同じ値へ戻す）",
    "end 行で終える"
  ],
  "副作用": {
    "なし": "archive は変更しない"
  },
  "エラー": {
    "invalid_argument": "軸名または個体IDが空、または空白や制御文字を含む"
  },
  "補足": [
    "セル番号は書かない。読込時に descriptor から再計算するため、食い違いが起きない"
  ]
}
*/
std::string encode_map_elites_snapshot(const MapElitesArchive& archive);

/*
{
  "責務": {
    "decode_map_elites_snapshot": "v1 形式の text から MapElitesArchive を復元する"
  },
  "引数": {
    "text": "encode_map_elites_snapshot が書いた v1 形式の文字列"
  },
  "戻り値": {
    "archive": "軸構成と elite を復元した archive"
  },
  "処理": [
    "ヘッダ行の版が v1 であることを確認する",
    "axis 行から軸構成を作り、MapElitesConfig の検査を通す",
    "elite 行ごとに数値を読み、archive へ投入する。投入結果は必ず added でなければならない",
    "end 行が最後にあり、その後に行が無いことを確認する"
  ],
  "エラー": {
    "invalid_argument": "版が違う、行の形式や数が不正、数値が読めない、軸構成や elite が不正、end 行が無い、同じセルや同じ個体の elite が重複する"
  },
  "補足": [
    "途中で切れた入力は end 行が無いため拒否する",
    "読込は空の archive を作ってから行うため、失敗時に呼び出し側へ部分的な結果は返らない"
  ]
}
*/
MapElitesArchive decode_map_elites_snapshot(const std::string& text);

} /* namespace kadoka::league */
