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
        return "その手は指せません。同じ手番のまま指し直してください。";
    }
    /* 未知の理由は理由コードを残して、原因を追えるようにする */
    return "指し手が不正です（理由: " + reason + "）。同じ手番のまま指し直してください。";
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

} // namespace kadoka::shogi::runtime
