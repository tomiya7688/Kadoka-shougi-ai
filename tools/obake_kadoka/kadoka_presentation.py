#!/usr/bin/env python3
"""かどかの台詞と画像の表示を、decision から分離して変換する。表示の ON/OFF は着手に影響させない。"""

from __future__ import annotations

from kadoka_core import KadokaError

# 公開の台詞（GUI に出す文字列）。reason code から文字列への対応。
PUBLIC_SPEECH = {
    "selected_here": "ここ",
    "win": "かった うれしい",
    "lose": "まけた",
}
# 脳内の思考の文字列（debug・analysis 用）。通常の GUI には全文を必ず出さない。
THOUGHT_TEXT = {
    "selected_here": "....ここ",
    "can_capture": "取れる",
    "many_places": "これ沢山動く",
    "mikan_found": "みかんある",
    "mikan_eat": "みかん食べる",
    "mikan_tasty": "おいしい",
}


# {
#   "責務": {"KadokaPresenter": "reason code を台詞と画像の表示へ変換する。表示 OFF では何も返さない"},
#   "処理": ["表示の有効・無効を保持する", "台詞の文字列を code から引く", "画像の表示可否を返す"],
#   "フィールド": {"enabled": "表示を有効にするか（bool）"},
#   "副作用": {},
#   "補足": "decision logic からは呼ばない。headless・league では無効にして同じ着手列を得る"
# }
class KadokaPresenter:
    # {
    #   "責務": {"__init__": "表示の有効・無効を受け取る"},
    #   "処理": ["bool か検査して保持する"],
    #   "引数": {"enabled": "表示を有効にするなら True"},
    #   "副作用": {},
    #   "エラー": {"KadokaError": "enabled が bool でないとき"}
    # }
    def __init__(self, enabled: bool) -> None:
        if not isinstance(enabled, bool):
            raise KadokaError("enabled は bool で指定してください")
        self.enabled = enabled

    # {
    #   "責務": {"public_line": "公開の台詞を返す。表示 OFF、または対応のない code なら None"},
    #   "処理": ["表示が無効なら None を返す", "公開の台詞の表から引く"],
    #   "引数": {"code": "reason code（selected_here・win・lose など）"},
    #   "戻り値": {"line": "台詞の文字列。無ければ None"}
    # }
    def public_line(self, code: str) -> str | None:
        if not self.enabled:
            return None
        return PUBLIC_SPEECH.get(code)

    # {
    #   "責務": {"thought_lines": "trace 1 件の reason code を、脳内の文字列の一覧にする"},
    #   "処理": ["表示が無効なら空の一覧を返す", "reason code を思考の文字列へ変える（対応のないものは除く）"],
    #   "引数": {"entry": "KadokaPlayer.trace の 1 件（reasons を持つ）"},
    #   "戻り値": {"lines": "思考の文字列の一覧"}
    # }
    def thought_lines(self, entry: dict) -> list[str]:
        if not self.enabled:
            return []
        return [THOUGHT_TEXT[code] for code in entry.get("reasons", []) if code in THOUGHT_TEXT]

    # {
    #   "責務": {"image_visible": "かどか画像を表示してよいかを返す"},
    #   "処理": ["表示の有効・無効を返す"],
    #   "戻り値": {"visible": "表示するなら True"}
    # }
    def image_visible(self) -> bool:
        return self.enabled
