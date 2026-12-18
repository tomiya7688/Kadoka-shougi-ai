#!/usr/bin/env python3
"""おばけ まるの発話（presentation）。安定した理由符号・イベント符号を文言へ変換する。

文言は決定に影響しない。engine は符号だけを返し、ここは読むだけにする（Issue #203）。
"""

from __future__ import annotations

from typing import Optional

# 理由符号と思考符号から発話への対応。ここを変えても決定結果は変わらない。
UTTERANCES = {
    "capture": "とれるのだ！",
    "promotion": "つよくなるのだ！",
    "attack": "なんかこれ強そうなのだ！",
    "forward": "すすむのだ！",
    "king_pressure": "おいつめたのだ！",
    "self_loss": "あぶないのだ……",
    "intuition": "なんかこれ強そうなのだ！",
    "abundance.P": "歩はたくさんいるのだ！",
    "scarcity.P": "これあんまりいないのだ？",
    "fruit.apple": "りんごなのだ！",
    "fruit.pear": "なしもあるのだ！",
    "fruit.compare": "どっちがおいしいのだ……？",
}
# 対応のない理由符号に使う既定の発話。
FALLBACK_UTTERANCE = "これなのだ！"
# 勝敗と駒取りのイベント符号から発話への対応（Issue #203 の指定3セリフ）。
EVENT_UTTERANCES = {
    "win": "勝ったのだ！まるつよいのだ！",
    "loss": "負けたのだ！しょんぼりなのだ...",
    "own_piece_captured": "ひどいのだ！",
}


# {
#   "責務": {"MaruPresentation": "発話の表示が有効かを持ち、符号を文言へ変換する。決定には渡さない"},
#   "フィールド": {"enabled": "発話を出すかどうか。False のときは常に None を返す"},
#   "補足": ["headless・benchmark・training では enabled を False にする"]
# }
class MaruPresentation:
    def __init__(self, enabled: bool = True) -> None:
        self.enabled = enabled

    # {
    #   "責務": {"utter_reason": "理由符号を発話へ変換する。対応のない符号には既定の発話を返す"},
    #   "処理": ["無効なら None を返す", "理由符号の文言を探す", "無ければ既定の文言を返す"],
    #   "引数": {"reason": "engine が返した理由符号（例: capture、abundance.P）"},
    #   "戻り値": {"text": "発話文。無効なら None"},
    #   "副作用": {}
    # }
    def utter_reason(self, reason: str) -> Optional[str]:
        if not self.enabled:
            return None
        return UTTERANCES.get(reason, FALLBACK_UTTERANCE)

    # {
    #   "責務": {"utter_event": "勝敗・駒取りのイベント符号を発話へ変換する"},
    #   "処理": ["無効なら None を返す", "イベント符号に対応する指定の文言を返す", "対応がなければ None を返す"],
    #   "引数": {"event": "イベント符号（win、loss、own_piece_captured）"},
    #   "戻り値": {"text": "発話文。無効または対応なしなら None"},
    #   "副作用": {}
    # }
    def utter_event(self, event: str) -> Optional[str]:
        if not self.enabled:
            return None
        return EVENT_UTTERANCES.get(event)
