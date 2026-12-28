#pragma once

#include "kadoka/mine_fox/fox_engine.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <iosfwd>

namespace kadoka::shogi::mine_fox {

/*
{
  "責務": { "decide_player_action": "Player API の観測に対して、コンの行動を1つ返す" },
  "処理": [
    "観測の SFEN から局面を作る。手番は SFEN を正とする",
    "FoxEngine で合法手を選ぶ。合法手が無い（終局を含む）場合は投了を返す"
  ],
  "引数": { "engine": "コンの Engine", "observation": "Player API の観測。持ち時間は使わない" },
  "戻り値": { "action": "着手または投了" },
  "副作用": { "engine": "乱数列と trace が進む" },
  "エラー": { "std::invalid_argument": "SFEN が不正" }
}
*/
[[nodiscard]] runtime::PlayerAction decide_player_action(FoxEngine& engine,
                                                         const runtime::PlayerObservation& observation);

/*
{
  "責務": { "serve_package": "AI Package の外部プロセスとして、行単位の対局プロトコルに応答する" },
  "処理": [
    "runtime の PersistentProcessAIBackend が送る request ... end を1件ずつ読む",
    "局面の着手要求には result と move（または action resign）を返す",
    "相入玉の合意要求には agreement decline を返す",
    "入力の終端で戻る。time_ms などの制限は探索しないため使わない"
  ],
  "引数": {
    "input": "要求の入力",
    "output": "応答の出力。応答ごとに flush する",
    "engine": "コンの Engine",
    "include_trace": "true なら info へ固有 trace の JSON を入れる。false なら選択理由だけを入れる"
  },
  "副作用": { "engine": "乱数列と trace が進む" },
  "エラー": { "std::invalid_argument": "request 行が無い、end の前に終端、sfen が無いか不正" }
}
*/
void serve_package(std::istream& input, std::ostream& output, FoxEngine& engine, bool include_trace);

} // namespace kadoka::shogi::mine_fox
