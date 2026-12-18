"""ヒトモドキの着手トークン。USI の着手文字列を整数 ID に変換する（Issue #315 の Game Adapter 部分）。

語彙: 盤上の着手 81×81×成り 2 = 13122 個、駒打ち 7 駒×81 マス = 567 個。合計 13689 個の着手 ID。
特殊トークン: PAD・MASK・START。着手 ID の後ろに並べる。
"""

from __future__ import annotations

import re

SQUARES = 81
DROP_PIECES = ("P", "L", "N", "S", "G", "B", "R")
BOARD_MOVES = SQUARES * SQUARES * 2
MOVE_VOCAB = BOARD_MOVES + len(DROP_PIECES) * SQUARES
PAD_ID = MOVE_VOCAB
MASK_ID = MOVE_VOCAB + 1
START_ID = MOVE_VOCAB + 2
VOCAB_SIZE = MOVE_VOCAB + 3

USI_PATTERN = re.compile(r"^([1-9][a-i])([1-9][a-i])(\+?)$|^([PLNSGBR])\*([1-9][a-i])$")


# {
#   "責務": {"square_index": "USI のマス表記（例 7g）を 0〜80 の番号にする"},
#   "処理": ["筋は 1〜9 を 0〜8 に、段は a〜i を 0〜8 にする", "番号は 筋・9 + 段 の形にする"],
#   "引数": {"text": "USI のマス表記 2 文字"},
#   "戻り値": {"index": "0〜80 の番号"},
#   "エラー": {"ValueError": "マス表記でない"}
# }
def square_index(text: str) -> int:
    if len(text) != 2 or text[0] not in "123456789" or text[1] not in "abcdefghi":
        raise ValueError(f"マス表記が不正です: {text}")
    return (int(text[0]) - 1) * 9 + (ord(text[1]) - ord("a"))


# {
#   "責務": {"parse_move_id": "USI の着手文字列を着手 ID にする"},
#   "処理": ["正規表現で盤上の着手か駒打ちかを判定する", "盤上は (元*81+先)*2+成り、駒打ちは 盤上の総数 + 駒種*81 + 先にする"],
#   "引数": {"usi": "USI の着手（例 7g7f、2b3a+、P*5e）"},
#   "戻り値": {"move_id": "0 以上 MOVE_VOCAB 未満の整数"},
#   "エラー": {"ValueError": "着手文字列が不正（終局の手や空文字を含む）"}
# }
def parse_move_id(usi: str) -> int:
    match = USI_PATTERN.match(usi)
    if match is None:
        raise ValueError(f"着手文字列が不正です: {usi!r}")
    if match.group(1):
        src = square_index(match.group(1))
        dst = square_index(match.group(2))
        return (src * SQUARES + dst) * 2 + (1 if match.group(3) else 0)
    piece = DROP_PIECES.index(match.group(4))
    return BOARD_MOVES + piece * SQUARES + square_index(match.group(5))


# {
#   "責務": {"move_id_to_usi": "着手 ID を USI の着手文字列に戻す"},
#   "処理": ["駒打ちか盤上かを範囲で判定する", "マスを USI の表記に直す"],
#   "引数": {"move_id": "0 以上 MOVE_VOCAB 未満の整数"},
#   "戻り値": {"usi": "USI の着手文字列"},
#   "エラー": {"ValueError": "範囲外の ID"}
# }
def move_id_to_usi(move_id: int) -> str:
    if not 0 <= move_id < MOVE_VOCAB:
        raise ValueError(f"着手 ID が範囲外です: {move_id}")

    def name(index: int) -> str:
        return f"{index // 9 + 1}{chr(ord('a') + index % 9)}"

    if move_id >= BOARD_MOVES:
        rest = move_id - BOARD_MOVES
        return f"{DROP_PIECES[rest // SQUARES]}*{name(rest % SQUARES)}"
    base, promo = divmod(move_id, 2)
    src, dst = divmod(base, SQUARES)
    return f"{name(src)}{name(dst)}{'+' if promo else ''}"
