#include "kadoka/runtime/illegal_move_view.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::shogi::runtime {
namespace {

/*
{
  "責務": { "illegal_reason_message": "違法手の理由コードを画面用の日本語文言へ変換する" },
  "処理": [
    "illegal_move は標準の文言を返す",
    "それ以外の理由は理由コードを含む汎用文言を返す"
  ],
  "引数": { "reason": "ActionResult の理由コード" },
  "戻り値": { "message": "画面に出す日本語の文言" },
  "補足": ["文言は表示だけに使い、判定や棋譜には使わない"]
}
*/
std::string illegal_reason_message(const std::string& reason) {
    /* 標準の理由は利用者に分かりやすい固定文言で返す */
    if (reason == "illegal_move") {
        return "その手は指せません。同じ手番のまま指し直してください。"; // 仮の値（#87）: 文言の根拠は本文に無い。画面ごとの調整は #97
    }
    /* 未知の理由は理由コードを残して、原因を追えるようにする */
    return "指し手が不正です（理由: " + reason + "）。同じ手番のまま指し直してください。"; // 仮の値（#87）: 文言の根拠は本文に無い。画面ごとの調整は #97
}

} // namespace

/*
{
  "責務": { "make_illegal_move_notice": "ActionResult と違法手の前の局面から、違法手の表示状態を作る" },
  "処理": [
    "Accepted なら表示しない値を返す",
    "reason が無い Illegal は不正な入力として拒否する",
    "理由コードを文言へ変換する",
    "before をそのまま保持し、手番と終局の値を違法手の前と同じにする"
  ],
  "引数": {
    "result": "判定する ActionResult",
    "before": "違法手を受けた時点の局面"
  },
  "戻り値": { "notice": "画面表示と再操作に使う IllegalMoveNotice" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": { "std::invalid_argument": "Illegal なのに reason が無い" }
}
*/
IllegalMoveNotice make_illegal_move_notice(const ActionResult& result, const Position& before) {
    IllegalMoveNotice notice{
        false, {}, {}, before, before.side_to_move(), false, false, {},
    };

    /* 合法に受理された手は違法手の表示を出さない */
    if (result.status != ActionResultStatus::Illegal) {
        return notice;
    }
    if (!result.reason.has_value() || result.reason->empty()) {
        throw std::invalid_argument("illegal action result requires reason");
    }

    notice.visible = true;
    notice.reason = *result.reason;
    notice.message = illegal_reason_message(*result.reason);
    /* 違法手では再操作を許し、終局や敗北は生成しない */
    notice.retry_allowed = true;
    notice.terminal = false;
    notice.character_event = "illegal_move";
    return notice;
}

/*
{
  "責務": { "apply_action_with_illegal_feedback": "1手を適用し、違法手なら盤面と手番を変えずに表示状態を返す" },
  "処理": [
    "apply_player_action で指し手を判定する",
    "違法手なら before をそのまま結果に入れ、表示状態を作る",
    "投了なら局面を変えず resigned を立てる",
    "合法手なら next_position を結果の局面にして advanced を立てる"
  ],
  "引数": {
    "before": "指し手を受けた時点の局面",
    "action": "プレイヤーの指し手または投了"
  },
  "戻り値": { "outcome": "次の局面・進行・違法手の表示状態" },
  "副作用": { "なし": "引数を変更しない" },
  "エラー": {
    "std::logic_error": "合法手なのに next_position が無い"
  },
  "補足": ["違法手でも局面は before と同一のままで、終局や自動敗北は生成しない（#87）"]
}
*/
ActionStepOutcome apply_action_with_illegal_feedback(const Position& before, const PlayerAction& action) {
    const NativeActionApplication application = apply_player_action(before, action);
    ActionStepOutcome outcome{before, false, false, {}};

    /* 違法手は盤面と手番を変えず、再操作用の表示状態だけを返す */
    if (application.result.status == ActionResultStatus::Illegal) {
        outcome.notice = make_illegal_move_notice(application.result, before);
        return outcome;
    }

    /* 投了は局面を変えず、終局結果の生成は呼び出し側に任せる */
    if (application.resigned) {
        outcome.resigned = true;
        outcome.notice = make_illegal_move_notice(application.result, before);
        return outcome;
    }

    /* 合法手は新しい局面へ進め、表示は出さない */
    if (!application.next_position.has_value()) {
        throw std::logic_error("accepted move must have next position");
    }
    outcome.position = *application.next_position;
    outcome.advanced = true;
    outcome.notice = make_illegal_move_notice(application.result, before);
    return outcome;
}

} // namespace kadoka::shogi::runtime
