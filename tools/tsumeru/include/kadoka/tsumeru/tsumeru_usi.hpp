#pragma once

/* {
  "責務": { "つめるやつの USI 境界（#196）": "標準入力の USI コマンドを読み、TsumeruEngine の探索結果を bestmove として返す" },
  "依存": ["tsumeru_engine.hpp（探索）", "kadoka/usi.hpp（指し手の読み書き）"],
  "補足": [
    "対応するコマンドは usi・isready・usinewgame・setoption（無視）・position・go・stop（無視。探索は同期）・quit",
    "go の nodes と movetime を SearchLimits に写す。無ければ設定の node_limit を使う",
    "合法手が無い局面では bestmove resign を返す（着手は runtime が検証する）"
  ]
} */

#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include <iosfwd>

namespace kadoka::tsumeru {

/* {
  "責務": { "run_tsumeru_usi": "USI のコマンドを入力の行ごとに処理し、quit で終わる" },
  "処理": [
    "行を空白で区切り、先頭のコマンドで処理を分ける",
    "go では探索を1回行い、info 行と bestmove 行を出力する",
    "quit が来るか入力が終わったら戻る"
  ],
  "引数": {
    "in": "USI の入力",
    "out": "USI の出力",
    "config": "エンジンの設定（seed・version・ノード上限など）"
  },
  "戻り値": { "exit_code": "正常終了なら 0" },
  "副作用": "in から読み、out へ書く",
  "エラー": "不正なコマンドや不正な局面は無視し、直前の状態を保つ（例外は投げない）"
} */
int run_tsumeru_usi(std::istream& in, std::ostream& out, const TsumeruEngineConfig& config = {});

} // namespace kadoka::tsumeru
