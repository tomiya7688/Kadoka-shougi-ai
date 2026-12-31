#pragma once

/*
{
  "責務": { "detail_report": "ダイナミックマシンの詳細表示（#323）に渡す値を JSON にまとめる（画面の描画は #323）" },
  "補足": ["依存: dynamic_machine（選択結果）と board_delta（特徴量）"]
}
*/

#include "kadoka/dynamic_machine/dynamic_machine.hpp"

#include <string>

namespace kadoka::dynamic_machine {

/*
{
  "責務": { "detail_report_json": "選択結果と着手前後の特徴量を表示用の JSON にする" },
  "処理": [
    "総量・候補ランキング・成分内訳を書く",
    "着手前後の利き・擬似合法手数・接触グラフと、構造・脅威・玉の危険度・合法手数の変化を書く",
    "盤面距離・潜在距離・Dynamic Cascade の時系列を書く"
  ],
  "引数": {
    "position": "choice を作った局面",
    "choice": "DynamicMachine::choose の結果"
  },
  "戻り値": { "json": "1行の JSON。利きは square_index 順の 0/1 の81文字（[黒, 白]）、辺は要素の整数" },
  "エラー": { "std::invalid_argument": "choice の手が position の手番の手でないとき" }
}
*/
[[nodiscard]] std::string detail_report_json(const shogi::Position& position, const DynamicChoice& choice);

} // namespace kadoka::dynamic_machine
