"""SFEN から盤面の面と文脈値を作る暫定の符号化（共有契約の確定までの仮の形式、Issue #402）。

共有 feature schema（#397-#401）が確定したら差し替える接続部分（Issue #402）。
常に手番側から見た向き（後手番は 180 度回転して手番を入れ替える）で表す。
"""

from __future__ import annotations

from typing import Any

import torch

PIECES = "PLNSGBRK"
PROMOTABLE = "PLNSBR"
PLANES = 28  # 自分 14 種 + 相手 14 種
CONTEXT_DIM = 16  # 自分の持駒 7 + 相手の持駒 7 + 後手番か 1 + 同一局面の出現回数 1
IN_SHAPE = (PLANES, 9, 9)
HAND_MAX = (18, 4, 4, 4, 4, 2, 2)


# {
#   "責務": {"encode_sfen": "SFEN を平坦な入力行（面 28*81 と文脈値 16）にする"},
#   "処理": ["盤の各駒を手番側から見た面へ置く", "持駒の枚数を最大枚数で割る", "手番と同一局面の回数（4 回で 1）を足す"],
#   "引数": {"sfen": "SFEN 文字列（盤・手番・持駒）", "repetition": "同一局面の出現回数。SFEN に無いので呼び出し側が与える"},
#   "戻り値": {"row": "(28*81 + 16,) の float32。升番号は 段*9 + 列（列 0 が 9 筋）"},
#   "エラー": {"ValueError": "盤の形・駒の文字・手番が不正な場合"}
# }
def encode_sfen(sfen: str, repetition: int = 0) -> Any:
    fields = sfen.split()
    if len(fields) < 3 or fields[1] not in ("b", "w") or len(fields[0].split("/")) != 9:
        raise ValueError(f"SFEN が不正です: {sfen}")
    board, side, hand = fields[:3]
    white = side == "w"
    planes = torch.zeros(PLANES, 81)
    for rank, text in enumerate(board.split("/")):
        col, promoted = 0, False
        for ch in text:
            if ch.isdigit():
                col += int(ch)
            elif ch == "+":
                promoted = True
            else:
                kind = ch.upper()
                if kind not in PIECES or col > 8 or (promoted and kind not in PROMOTABLE):
                    raise ValueError(f"SFEN の盤が不正です: {sfen}")
                index = 8 + PROMOTABLE.index(kind) if promoted else PIECES.index(kind)
                own = ch.isupper() != white
                square = rank * 9 + col
                planes[index if own else 14 + index, 80 - square if white else square] = 1.0
                col, promoted = col + 1, False
        if col != 9:
            raise ValueError(f"SFEN の段の升数が 9 ではありません: {sfen}")
    context = torch.zeros(CONTEXT_DIM)
    if hand != "-":
        count = 0
        for ch in hand:
            if ch.isdigit():
                count = count * 10 + int(ch)
                continue
            kind = ch.upper()
            if kind not in PIECES[:7]:
                raise ValueError(f"SFEN の持駒が不正です: {sfen}")
            slot = PIECES.index(kind)
            context[slot if ch.isupper() != white else 7 + slot] = (count or 1) / HAND_MAX[slot]
            count = 0
    context[14] = float(white)
    context[15] = min(repetition, 4) / 4.0
    return torch.cat([planes.flatten(), context])
