"""泉のクリスタルスライムの特徴量（shogi_resnet_features_v1）。SFEN の盤・持ち駒・手番を (43, 9, 9) の面にする。

設計: doc/ai/CRYSTAL_SLIME_V0.md の「特徴量」。手数は使わない。盤の向きは絶対座標。
"""

from __future__ import annotations

import re

import numpy as np

FEATURE_SCHEMA = "shogi_resnet_features_v1"
IN_CHANNELS = 43
BOARD_SIZE = 9
HAND_MAX_COUNT = 18  # 持ち駒の枚数を割る数（歩の最大枚数）。仮の値、#397

# 盤上の駒の種類（成り駒を含む 14 種）。チャンネルの並びの正本。
PIECE_ORDER = ("P", "L", "N", "S", "G", "B", "R", "+P", "+L", "+N", "+S", "+B", "+R", "K")
# 持ち駒の種類（成らない 7 種）。
HAND_ORDER = ("P", "L", "N", "S", "G", "B", "R")

_BOARD_TOKEN = re.compile(r"\+?[PLNSGBRKplnsgbrk]")
_HAND_TOKEN = re.compile(r"(\d*)([PLNSGBRplnsgbr])")


# {
#   "責務": {"parse_sfen_fields": "SFEN を盤・手番・持ち駒の 3 つに分けて検査する"},
#   "処理": ["空白で区切り、盤・手番・持ち駒の 3 つ以上を確かめる", "盤の段が 9 つあることを確かめる"],
#   "引数": {"sfen": "SFEN 文字列（手数は任意）"},
#   "戻り値": {"fields": "(盤, 手番, 持ち駒) の組"}
# }
def parse_sfen_fields(sfen: str) -> tuple[str, str, str]:
    parts = sfen.strip().split()
    if len(parts) < 3:
        raise ValueError(f"SFEN の欄が足りません: {sfen!r}")
    board, side, hand = parts[0], parts[1], parts[2]
    if board.count("/") != BOARD_SIZE - 1:
        raise ValueError(f"SFEN の段の数が 9 ではありません: {sfen!r}")
    if side not in ("b", "w"):
        raise ValueError(f"SFEN の手番が b か w ではありません: {sfen!r}")
    return board, side, hand


# {
#   "責務": {"encode_sfen": "SFEN を shogi_resnet_features_v1 の (43, 9, 9) 面にする"},
#   "処理": [
#     "盤の各段を左上（1一）から読み、先手（大文字）と後手（小文字）の駒をチャンネルに置く",
#     "持ち駒を先手・後手ごとに数え、枚数 / 18 の定数面にする",
#     "手番が先手なら 42 番の面を 1 にする"
#   ],
#   "引数": {"sfen": "SFEN 文字列"},
#   "戻り値": {"planes": "float32 の (43, 9, 9) 配列"}
# }
def encode_sfen(sfen: str) -> np.ndarray:
    board, side, hand = parse_sfen_fields(sfen)
    planes = np.zeros((IN_CHANNELS, BOARD_SIZE, BOARD_SIZE), dtype=np.float32)
    rows = board.split("/")
    for row, text in enumerate(rows):
        col = 0
        pos = 0
        while pos < len(text):
            ch = text[pos]
            if ch.isdigit():
                # 空マスの連続。1 から 9 の数字だけを許す
                count = int(ch)
                if count < 1 or count > BOARD_SIZE:
                    raise ValueError(f"SFEN の空マス数が不正です: {sfen!r}")
                col += count
                pos += 1
                continue
            match = _BOARD_TOKEN.match(text, pos)
            if match is None:
                raise ValueError(f"SFEN の駒の文字が不正です: {sfen!r}")
            token = match.group(0)
            pos = match.end()
            if col >= BOARD_SIZE:
                raise ValueError(f"SFEN の段の幅が 9 を超えています: {sfen!r}")
            # 大文字は先手、小文字は後手。成りは「+」を除いた種類で引く
            owner_offset = 0 if token.lstrip("+").isupper() else len(PIECE_ORDER)
            kind = PIECE_ORDER.index(token.upper())
            planes[owner_offset + kind, row, col] = 1.0
            col += 1
        if col != BOARD_SIZE:
            raise ValueError(f"SFEN の段の幅が 9 ではありません: {sfen!r}")
    # 持ち駒: 先手は 28〜34、後手は 35〜41
    if hand != "-":
        counts = {"black": [0] * len(HAND_ORDER), "white": [0] * len(HAND_ORDER)}
        consumed = 0
        for match in _HAND_TOKEN.finditer(hand):
            num, piece = match.group(1), match.group(2)
            consumed += len(match.group(0))
            n = int(num) if num else 1
            owner = "black" if piece.isupper() else "white"
            counts[owner][HAND_ORDER.index(piece.upper())] += n
        if consumed != len(hand):
            raise ValueError(f"SFEN の持ち駒が不正です: {sfen!r}")
        for owner, base in (("black", 28), ("white", 35)):
            for kind, n in enumerate(counts[owner]):
                planes[base + kind, :, :] = n / HAND_MAX_COUNT
    # 手番: 先手番なら 42 番の面を 1 にする
    if side == "b":
        planes[42, :, :] = 1.0
    return planes
