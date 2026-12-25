#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/player_api.hpp"

#include <string>

namespace kadoka::shogi::runtime {

/*
{
  "責務": { "IllegalMoveNotice": "違法手の画面表示に必要な状態と文言を、GUI や CLI に依存せず保持する" },
  "フィールド": {
    "visible": "違法手の表示を出すかどうか（ActionResult が illegal の時だけ true）",
    "reason": "ActionResult の理由コード（例: illegal_move）。表示しない時は空",
    "message": "画面に出す日本語の文言。表示しない時は空",
    "position": "表示後に使う局面。違法手の前の局面と同一（盤面・手番を変えない）",
    "side_to_move": "再操作する側の手番。違法手の前と同一",
    "retry_allowed": "同じ手番のまま指し直せるかどうか",
    "terminal": "終局結果を生成したかどうか。違法手では常に false",
    "character_event": "キャラクター発話フックのイベント名。文言は持たない（空は表示しない時）"
  },
  "補足": [
    "違法手を棋譜の合法着手として扱わず、自動敗北にもしない",
    "API・GUI・CLI は同じ ActionResult の意味から、この値を作る"
  ]
}
*/
struct IllegalMoveNotice {
    bool visible{false};
    std::string reason{};
    std::string message{};
    Position position;
    Color side_to_move{Color::Black};
    bool retry_allowed{false};
    bool terminal{false};
    std::string character_event{};
};

/*
{
  "責務": { "make_illegal_move_notice": "ActionResult と違法手の前の局面から、違法手の表示状態を作る" },
  "処理": [
    "ActionResult が Accepted なら表示しない値を返す",
    "理由コードを日本語の文言へ変換する（未知の理由は理由コードを含む汎用文言）",
    "違法手の前の局面をそのまま保持し、手番を変えず、終局を生成しない値を作る"
  ],
  "引数": {
    "result": "判定する ActionResult（status と reason）",
    "before": "違法手を受けた時点の局面。変更されない"
  },
  "戻り値": { "notice": "画面表示と再操作に使う IllegalMoveNotice" },
  "副作用": { "なし": "局面・ActionResult を変更しない" },
  "エラー": { "std::invalid_argument": "Illegal なのに reason が無い（通常は deserialize 側で拒否済み）" },
  "補足": [
    "next_position が無いことは呼び出し側で確認済みの前提とし、この関数は before を正本として扱う"
  ]
}
*/
[[nodiscard]] IllegalMoveNotice make_illegal_move_notice(const ActionResult& result, const Position& before);

/*
{
  "責務": { "ActionStepOutcome": "1回の指し手の適用結果を、次の局面・進行・違法手の表示状態として1つにまとめる" },
  "フィールド": {
    "position": "適用後の局面。合法手なら次の局面、違法手と投了なら入力と同一（盤面・手番を変えない）",
    "advanced": "合法手で局面が進んだかどうか。違法手と投了では false",
    "resigned": "投了を受理したかどうか。終局結果の生成は呼び出し側に任せる",
    "notice": "違法手の表示状態。合法手と投了では visible が false で、その時の notice.position は入力の局面"
  },
  "補足": [
    "違法手の後も同じ手番のまま、outcome.position を前提に次の指し手を受け付ける（再操作）",
    "GUI・CLI・API は同じ ActionResult の意味から、この構造を使う"
  ]
}
*/
struct ActionStepOutcome {
    Position position;
    bool advanced{false};
    bool resigned{false};
    IllegalMoveNotice notice{};
};

/*
{
  "責務": { "apply_action_with_illegal_feedback": "1手を適用し、違法手なら盤面と手番を変えずに表示状態を返す" },
  "処理": [
    "apply_player_action で指し手を判定する",
    "違法手なら before を変えずに保持し、make_illegal_move_notice で表示状態を作る",
    "投了なら局面を変えずに resigned を true にする",
    "合法手なら next_position を新しい局面にし、advanced を true にする"
  ],
  "引数": {
    "before": "指し手を受けた時点の局面。変更されない",
    "action": "プレイヤーの指し手または投了"
  },
  "戻り値": { "outcome": "次の局面・進行・違法手の表示状態をまとめた結果" },
  "副作用": { "なし": "引数の局面と行動を変更しない" },
  "エラー": {
    "std::invalid_argument": "move 行動に move が無い、または Illegal なのに reason が無い（apply_player_action から伝播）",
    "std::logic_error": "合法手なのに next_position が無い（内部の不変条件の破れ）"
  },
  "補足": ["違法手を棋譜の合法着手として扱わず、自動敗北や終局結果も作らない（#87）"]
}
*/
[[nodiscard]] ActionStepOutcome apply_action_with_illegal_feedback(const Position& before, const PlayerAction& action);

} // namespace kadoka::shogi::runtime
