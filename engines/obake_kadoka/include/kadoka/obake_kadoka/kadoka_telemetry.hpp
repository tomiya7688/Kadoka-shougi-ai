#pragma once

#include "kadoka/obake_kadoka/kadoka_engine.hpp"
#include "kadoka/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::obake_kadoka {

/* {
  "責務": { "serialize_rejected_jsonl": "Core に拒否された提案の telemetry を JSON Lines の文字列にする（合法手の棋譜とは別ストリーム）" },
  "処理": [
    "拒否記録を1件ずつ1行の JSON にする",
    "schema を kadoka.obake_rejected、version を 1 として各行に入れる",
    "記録の順序を変えずに連結する"
  ],
  "引数": { "records": "拒否された提案の記録の列" },
  "戻り値": { "jsonl": "1行1件の JSON Lines。記録が無ければ空" },
  "補足": [
    "出力は合法手の棋譜（serialize_legal_game_jsonl）と混ぜない",
    "正式な TrainingRecord schema は #6 の担当。ここではこのストリーム専用の形式（schema 名で区別）を定める"
  ]
} */
std::string serialize_rejected_jsonl(const std::vector<KadokaRejectedRecord>& records);

/* {
  "責務": { "serialize_legal_game_jsonl": "Core に受理された手の列を、対局ごとの合法手の JSON Lines にする" },
  "処理": [
    "受理された手を先頭から順に1行ずつ書く",
    "各行に schema kadoka.obake_legal_move、version 1、対局番号、手番の番号（0始まり）、USI を入れる"
  ],
  "引数": {
    "accepted": "Core に受理された手の列（Runtime の accepted_moves）",
    "game_index": "対局の番号"
  },
  "戻り値": { "jsonl": "1行1手の JSON Lines。手が無ければ空" },
  "補足": ["拒否された手は含めない。拒否は serialize_rejected_jsonl の側へ書く"]
} */
std::string serialize_legal_game_jsonl(const std::vector<Move>& accepted, std::uint64_t game_index);

} // namespace kadoka::shogi::obake_kadoka
