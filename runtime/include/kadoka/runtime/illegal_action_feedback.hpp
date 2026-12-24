#pragma once

#include "kadoka/runtime/player_api.hpp"

#include <functional>
#include <optional>
#include <string>

namespace kadoka::shogi::runtime {

/* {
  "責務": "違法手の結果を、盤面と手番を変えない表示用の状態へ変換する",
  "処理": [
    "1: illegal のとき、盤面と手番は違法手の前の局面の値を返す",
    "2: illegal のとき、同じ手番の再入力を許可し、終局結果は作らない",
    "3: reason をキャラクター発話フックの識別子として渡す"
  ],
  "引数": {},
  "戻り値": "表示・再操作・発話フックに使う状態",
  "副作用": "なし",
  "エラー": "illegal と next_position/resigned の組み合わせが矛盾する時は invalid_argument",
  "フィールド": {
    "illegal": "illegal のとき true。accepted のとき false",
    "reason": "ActionResult の reason。illegal のとき illegal_move",
    "sfen": "表示する局面の SFEN。illegal のときは違法手の前の局面のまま",
    "side_to_move": "表示する手番。illegal のときは違法手の前の手番のまま",
    "retry_allowed": "同じ手番のまま再入力できるか。illegal のとき true",
    "speech_hook": "キャラクター発話フックの識別子。reason と同じ値"
  },
  "補足": "GUI・API・CLI は同じ ActionResult の意味をこの状態から使う。セリフ本文は非対象"
} */
struct IllegalActionFeedback {
    bool illegal{false};
    std::string reason{};
    std::string sfen{};
    Color side_to_move{Color::Black};
    bool retry_allowed{false};
    std::string speech_hook{};
};

/* {
  "責務": "違法手の表示が行われた時に、キャラクター発話などの接続先へ状態を渡す",
  "処理": "illegal の時だけ、IllegalActionFeedback を引数に1回呼び出す",
  "引数": {"feedback": "違法手の表示用の状態"},
  "戻り値": "なし",
  "副作用": "利用者が登録した関数の内部処理に従う",
  "エラー": "関数内で投げられた例外はそのまま伝播する",
  "補足": "空の関数を渡すと何もしない。盤面や手番は変更できない（const 参照）"
} */
using IllegalActionHook = std::function<void(const IllegalActionFeedback& feedback)>;

/* {
  "責務": "apply_player_action の結果と表示用の状態を1つにまとめる",
  "処理": "next_position は accepted の時だけ値を持ち、feedback は常に設定される",
  "引数": {},
  "戻り値": "次の局面（ある時）、表示用の状態、投了の有無",
  "副作用": "なし",
  "エラー": "なし",
  "フィールド": {
    "next_position": "accepted の時だけ新しい局面。illegal の時は空",
    "feedback": "表示・再操作に使う状態",
    "resigned": "投了の時 true"
  },
  "補足": "illegal の時は next_position が空のままなので、呼び出し側は現在の局面を保持する"
} */
struct ActionFeedbackResult {
    std::optional<Position> next_position{};
    IllegalActionFeedback feedback{};
    bool resigned{false};
};

/* {
  "責務": "適用結果と違法手の前の局面から、表示用の状態を作る",
  "処理": [
    "1: result が illegal なら、next_position と resigned が無いことを確かめる",
    "2: illegal なら before の SFEN と手番を使い、retry_allowed を true にする",
    "3: accepted なら next_position があることを確かめ、その局面の SFEN と手番を使う"
  ],
  "引数": {
    "before": "適用前の局面（変更しない）",
    "application": "apply_player_action の戻り値"
  },
  "戻り値": "表示・再操作・発話フックに使う状態",
  "副作用": "なし",
  "エラー": "illegal と next_position/resigned の組み合わせが矛盾する時は invalid_argument",
  "補足": "終局結果は作らない。投了の終局は呼び出し側の責務"
} */
[[nodiscard]] IllegalActionFeedback make_action_feedback(const Position& before,
                                                         const NativeActionApplication& application);

/* {
  "責務": "1手を適用し、違法手なら盤面と手番を変えずに再操作できる結果を返す",
  "処理": [
    "1: apply_player_action で合法性を判定する",
    "2: make_action_feedback で表示用の状態を作る",
    "3: illegal の時だけ hook を呼ぶ"
  ],
  "引数": {
    "position": "現在の局面（変更しない）",
    "action": "プレイヤーの行動",
    "hook": "違法手の時に呼ぶ接続先。空なら呼ばない"
  },
  "戻り値": "次の局面（accepted の時のみ）と表示用の状態",
  "副作用": "hook が指定され、違法手の時だけ hook の内部処理が走る",
  "エラー": "move 行動に move が無い時は invalid_argument（apply_player_action に従う）",
  "補足": "違法手を理由に自動敗北させない。同じ position で再度 action を渡せば再操作できる"
} */
[[nodiscard]] ActionFeedbackResult apply_action_with_feedback(const Position& position, const PlayerAction& action,
                                                              const IllegalActionHook& hook = {});

} // namespace kadoka::shogi::runtime
