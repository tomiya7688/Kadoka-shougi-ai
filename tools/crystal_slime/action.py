"""泉のクリスタルスライムの行動符号化（shogi_action_v1）。USI の指し手を方策の番号にする。

設計: doc/ai/CRYSTAL_SLIME_V0.md の「行動符号化」。
盤上の移動は 13122 通り、駒打ちは 567 通り。番号の割り当てを変えたら版を上げる。
"""

from __future__ import annotations

import re

from .features import HAND_ORDER

ACTION_SCHEMA = "shogi_action_v1"
BOARD_MOVE_COUNT = 81 * 81 * 2  # 移動元 × 移動先 × 成りの有無
DROP_COUNT = len(HAND_ORDER) * 81  # 持ち駒の種類 × 打つ先
POLICY_DIM = BOARD_MOVE_COUNT + DROP_COUNT  # 13689

_BOARD_MOVE = re.compile(r"^([1-9][a-i])([1-9][a-i])(\+?)$")
_DROP = re.compile(r"^([PLNSGBR])\*([1-9][a-i])$")


# {
#   "責務": {"square_index": "USI の升（例 7g）を 0〜80 の番号にする"},
#   "処理": ["段（a〜i）を行、筋（9〜1）を列として 9 × 行 + 列 を返す"],
#   "引数": {"square": "USI の升"},
#   "戻り値": {"index": "0〜80 の番号"}
# }
def square_index(square: str) -> int:
    file_no = int(square[0])
    rank_no = ord(square[1]) - ord("a") + 1
    return (rank_no - 1) * 9 + (9 - file_no)


# {
#   "責務": {"index_square": "square_index の逆変換"},
#   "処理": ["行と列から筋（1〜9）と段（a〜i）を作る"],
#   "引数": {"index": "0〜80 の番号"},
#   "戻り値": {"square": "USI の升"}
# }
def index_square(index: int) -> str:
    row, col = divmod(index, 9)
    return f"{9 - col}{chr(ord('a') + row)}"


# {
#   "責務": {"action_index": "USI の指し手を shogi_action_v1 の番号にする"},
#   "処理": [
#     "駒打ち（例 P*5e）なら 13122 + 持ち駒の種類 × 81 + 打つ先を返す",
#     "盤上の移動（例 7g7f・2b3c+）なら ((移動元 × 81) + 移動先) × 2 + 成り を返す",
#     "どちらでもなければ ValueError にする"
#   ],
#   "引数": {"usi": "USI の指し手"},
#   "戻り値": {"index": "0 以上 POLICY_DIM 未満の番号"}
# }
def action_index(usi: str) -> int:
    drop = _DROP.match(usi)
    if drop is not None:
        kind = HAND_ORDER.index(drop.group(1))
        return BOARD_MOVE_COUNT + kind * 81 + square_index(drop.group(2))
    move = _BOARD_MOVE.match(usi)
    if move is not None:
        src = square_index(move.group(1))
        dst = square_index(move.group(2))
        promote = 1 if move.group(3) == "+" else 0
        return (src * 81 + dst) * 2 + promote
    raise ValueError(f"符号化できない指し手です: {usi!r}")


# {
#   "責務": {"usi_from_index": "action_index の逆変換"},
#   "処理": ["盤上の番号なら移動元・移動先・成りから USI を作る", "駒打ちの番号なら持ち駒の種類と打つ先から USI を作る"],
#   "引数": {"index": "0 以上 POLICY_DIM 未満の番号"},
#   "戻り値": {"usi": "USI の指し手"}
# }
def usi_from_index(index: int) -> str:
    if not 0 <= index < POLICY_DIM:
        raise ValueError(f"方策の番号が範囲外です: {index}")
    if index >= BOARD_MOVE_COUNT:
        rest = index - BOARD_MOVE_COUNT
        kind, dst = divmod(rest, 81)
        return f"{HAND_ORDER[kind]}*{index_square(dst)}"
    pair, promote = divmod(index, 2)
    src, dst = divmod(pair, 81)
    return f"{index_square(src)}{index_square(dst)}{'+' if promote else ''}"
