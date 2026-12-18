# 観測表現（observation）: SFEN の盤面・持ち駒・手番を、駒の識別だけの数値ベクトルにする。
# 駒の動き・禁則・合法条件は表現に含めない（Level 1: 盤面の表現のみを与える）。

from __future__ import annotations

from typing import List

from .vocab import SQUARES

# 駒の識別番号。0 は空升、1〜16 は成らない駒（先手8＋後手8）、17〜28 は成駒（先手6＋後手6）
EMPTY_TOKEN = 0
TOKEN_COUNT = 29
BASE_PIECES = "PLNSGBRK"
PROMOTABLE_PIECES = "PLNSBR"
# 持ち駒として数える駒種（玉は持ち駒にならない）
HAND_PIECES = "PLNSGBR"
# 持ち駒の枚数の最大値（歩は18枚）。枚数は 0〜18 の one-hot で表す（小さな数値の差に埋もれないため）
HAND_MAX_COUNT = 18
HAND_SLOTS = len(HAND_PIECES) * 2
OBSERVATION_DIM = SQUARES * TOKEN_COUNT + HAND_SLOTS * (HAND_MAX_COUNT + 1) + 1


# {
#   "責務": {"piece_token": "SFEN の駒1字（成りの+は別引数）を識別番号へ変換する"},
#   "処理": ["大文字なら先手、小文字なら後手とする", "成りなら成駒の番号を選ぶ", "成らないなら通常の番号を選ぶ"],
#   "引数": {"letter": "SFEN の駒文字（例: P, p）", "promoted": "成駒かどうか"},
#   "戻り値": {"token": "1〜28 の識別番号"},
#   "エラー": {"不正な駒": "駒文字が語彙に無い、または成れない駒種なら ValueError"}
# }
def piece_token(letter: str, promoted: bool) -> int:
    # 先手は大文字、後手は小文字で表す
    color = 0 if letter.isupper() else 1
    kind = letter.upper()
    if promoted:
        if kind not in PROMOTABLE_PIECES:
            raise ValueError(f"成れない駒です: {letter}")
        return 17 + color * len(PROMOTABLE_PIECES) + PROMOTABLE_PIECES.index(kind)
    if kind not in BASE_PIECES:
        raise ValueError(f"駒文字が不正です: {letter}")
    return 1 + color * len(BASE_PIECES) + BASE_PIECES.index(kind)


# {
#   "責務": {"parse_board": "SFEN の盤面部から、升ごとの識別番号の列を作る"},
#   "処理": ["段を / で区切る", "数字は空升として数える", "+ は次の駒を成駒として扱う", "升数が81になることを確かめる"],
#   "引数": {"board": "SFEN の盤面部（例: lnsgkgsnl/...）"},
#   "戻り値": {"tokens": "81 個の識別番号（SFEN の並び順）"},
#   "エラー": {"升数不一致": "升数が81にならない、または駒文字が不正なら ValueError"}
# }
def parse_board(board: str) -> List[int]:
    tokens: List[int] = []
    promoted = False
    for char in board:
        if char == "/":
            continue
        if char == "+":
            promoted = True
            continue
        if char.isdigit():
            tokens.extend([EMPTY_TOKEN] * int(char))
            continue
        tokens.append(piece_token(char, promoted))
        promoted = False
    if len(tokens) != SQUARES:
        raise ValueError(f"盤面の升数が81ではありません: {len(tokens)}")
    return tokens


# {
#   "責務": {"parse_hands": "SFEN の持ち駒部から、先手・後手の駒種ごとの枚数を one-hot の列にする"},
#   "処理": ["- は持ち駒なしとして扱う", "数字は次の駒の枚数とする", "先手（大文字）と後手（小文字）に分ける", "HAND_PIECES の順に枚数を one-hot（0〜18）にして並べる"],
#   "引数": {"hands": "SFEN の持ち駒部（例: 2P3p や -）"},
#   "戻り値": {"onehot": "先手7種・後手7種それぞれ19個の0/1（計266個）"},
#   "エラー": {"ValueError": "駒文字が持ち駒の対象外、または枚数が上限を超える"}
# }
def parse_hands(hands: str) -> List[float]:
    black = [0] * len(HAND_PIECES)
    white = [0] * len(HAND_PIECES)
    if hands != "-":
        count = 0
        for char in hands:
            if char.isdigit():
                count = count * 10 + int(char)
                continue
            kind = char.upper()
            if kind not in HAND_PIECES:
                raise ValueError(f"持ち駒の文字が不正です: {char}")
            amount = count if count > 0 else 1
            target = black if char.isupper() else white
            target[HAND_PIECES.index(kind)] += amount
            count = 0
    values: List[float] = []
    for amount in black + white:
        if amount > HAND_MAX_COUNT:
            raise ValueError(f"持ち駒の枚数が上限を超えています: {amount}")
        values.extend(1.0 if amount == k else 0.0 for k in range(HAND_MAX_COUNT + 1))
    return values


# {
#   "責務": {"encode_observation": "SFEN 1行から、モデルへ渡す観測ベクトルを作る（駒の識別のみ）"},
#   "処理": ["盤面を識別番号にする", "升ごとに識別番号の one-hot を作る", "持ち駒の枚数を one-hot にして連結する", "手番（先手なら1）を連結する"],
#   "引数": {"sfen": "SFEN 1行（盤面 手番 持ち駒 手数）"},
#   "戻り値": {"vector": "OBSERVATION_DIM 個の float のリスト（盤 2349 + 持ち駒 266 + 手番 1）"},
#   "エラー": {"不正なSFEN": "項目が4つでない・盤面や持ち駒が不正なら ValueError"}
# }
def encode_observation(sfen: str) -> List[float]:
    fields = sfen.split(" ")
    if len(fields) != 4:
        raise ValueError("SFEN は 盤面・手番・持ち駒・手数 の4項目である必要があります")
    board, side, hands, _ply = fields
    if side not in ("b", "w"):
        raise ValueError(f"手番が不正です: {side}")
    tokens = parse_board(board)
    vector = [0.0] * (SQUARES * TOKEN_COUNT)
    for square, token in enumerate(tokens):
        vector[square * TOKEN_COUNT + token] = 1.0
    vector.extend(parse_hands(hands))
    vector.append(1.0 if side == "b" else 0.0)
    return vector
