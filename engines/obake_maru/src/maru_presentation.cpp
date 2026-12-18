#include "kadoka/obake_maru/maru_presentation.hpp"

#include <utility>

namespace kadoka::shogi::obake_maru {

/*
{
  "責務": { "MaruPresenter::MaruPresenter": "発話の有無と文言の表を受け取る" },
  "引数": {
    "enabled": "発話を出すなら真",
    "catalog": "文言の表"
  }
}
*/
MaruPresenter::MaruPresenter(bool enabled, MaruSpeechCatalog catalog)
    : enabled_(enabled), catalog_(std::move(catalog)) {}

/*
{
  "責務": { "MaruPresenter::speech_for_event": "キャラクターのイベントを発話文にする" },
  "処理": ["発話が無効なら何も返さない", "イベントに対応する文言を返す"],
  "引数": { "event": "勝ち・負け・自駒を取られた" },
  "戻り値": { "speech": "発話文。無効なら nullopt" }
}
*/
std::optional<std::string> MaruPresenter::speech_for_event(MaruCharacterEvent event) const {
    if (!enabled_) {
        return std::nullopt;
    }
    switch (event) {
    case MaruCharacterEvent::Win:
        return catalog_.win;
    case MaruCharacterEvent::Loss:
        return catalog_.loss;
    case MaruCharacterEvent::OwnPieceCaptured:
        return catalog_.own_piece_captured;
    }
    return std::nullopt;
}

/*
{
  "責務": { "MaruPresenter::speech_for_reason": "理由コードと駒の種類を発話文にする" },
  "処理": ["発話が無効なら何も返さない", "理由コードに対応する文言を返す（歩の多さは歩専用の文言）"],
  "引数": {
    "reason": "理由コード",
    "piece": "たくさん・希少の理由で動かした駒の種類"
  },
  "戻り値": { "speech": "発話文。無効なら nullopt" }
}
*/
std::optional<std::string> MaruPresenter::speech_for_reason(MaruReasonCode reason, PieceType piece) const {
    if (!enabled_) {
        return std::nullopt;
    }
    switch (reason) {
    case MaruReasonCode::Capture:
        return catalog_.capture;
    case MaruReasonCode::Promotion:
        return catalog_.promotion;
    case MaruReasonCode::Forward:
        return catalog_.forward;
    case MaruReasonCode::Attack:
        return catalog_.attack;
    case MaruReasonCode::Abundance:
        return piece == PieceType::Pawn ? catalog_.pawn_abundance : catalog_.abundance;
    case MaruReasonCode::Scarcity:
        return catalog_.scarcity;
    case MaruReasonCode::KingPressure:
        return catalog_.king_pressure;
    case MaruReasonCode::SelfLoss:
        return catalog_.self_loss;
    case MaruReasonCode::KingDanger:
        return catalog_.king_danger;
    case MaruReasonCode::CheckResponse:
        return catalog_.check_response;
    case MaruReasonCode::Intuition:
        return catalog_.intuition;
    case MaruReasonCode::Fallback:
        return catalog_.fallback;
    }
    return std::nullopt;
}

/*
{
  "責務": { "MaruPresenter::speech_for_fruit": "Fruit Thought の種類を発話文にする" },
  "処理": ["発話が無効なら何も返さない", "果物の種類に対応する文言を返す"],
  "引数": { "kind": "Fruit Thought の種類" },
  "戻り値": { "speech": "発話文。無効なら nullopt" }
}
*/
std::optional<std::string> MaruPresenter::speech_for_fruit(MaruFruitKind kind) const {
    if (!enabled_) {
        return std::nullopt;
    }
    switch (kind) {
    case MaruFruitKind::Apple:
        return catalog_.fruit_apple;
    case MaruFruitKind::Pear:
        return catalog_.fruit_pear;
    case MaruFruitKind::Compare:
        return catalog_.fruit_compare;
    }
    return std::nullopt;
}

/*
{
  "責務": { "detect_own_piece_captured": "相手の着手で、まるの駒が取られたかを判定する" },
  "処理": [
    "着手前の局面で手番が まる の相手であることを確かめる",
    "移動先にまるの駒があるかを調べる"
  ],
  "引数": {
    "before": "着手前の局面",
    "move": "相手の着手",
    "maru_color": "まるの色"
  },
  "戻り値": { "captured": "まるの駒（種類によらない）が取られたなら真" }
}
*/
bool detect_own_piece_captured(const Position& before, const Move& move, Color maru_color) {
    // 手番がまるの側なら、取られた出来事ではない
    if (before.side_to_move() == maru_color) {
        return false;
    }
    const Piece target = before.at(move.to);
    return !target.empty() && target.color == maru_color;
}

} // namespace kadoka::shogi::obake_maru
