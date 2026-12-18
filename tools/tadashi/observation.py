# 観測表現（observation）: SFEN の盤面・持ち駒・手番を、駒の識別だけの数値ベクトルにする。
# 駒の動き・禁則・合法条件は表現に含めない（Level 1: 盤面の表現のみを与える）。

from __future__ import annotations

from typing import Dict, List, Optional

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


# 観測指標（emergent）用の盤面の格子。SFEN の並び順（0 が 9一、80 が 1九）を 9 列の格子として扱う。
# 将棋の駒の動き（利き）は使わず、升の隣接だけを数える（観測のみ、モデルの入力には入らない）。
BOARD_FILES = 9
BOARD_RANKS = 9
# 玉の隣接方向（縦横斜めの8方向）
NEIGHBOR_OFFSETS = ((-1, -1), (-1, 0), (-1, 1), (0, -1), (0, 1), (1, -1), (1, 0), (1, 1))


# {
#   "責務": {"token_owner": "識別番号から所有者を返す（先手 0、後手 1、空升 -1）"},
#   "処理": ["空升なら -1 を返す", "1〜8 と 17〜22 は先手とする", "それ以外は後手とする"],
#   "引数": {"token": "識別番号（0〜28）"},
#   "戻り値": {"owner": "0（先手）・1（後手）・-1（空）"}
# }
def token_owner(token: int) -> int:
    if token == EMPTY_TOKEN:
        return -1
    if 1 <= token <= 8 or 17 <= token <= 22:
        return 0
    return 1


# {
#   "責務": {"find_king": "盤面の識別番号の列から、指定した手番の玉の升を探す"},
#   "処理": ["玉の識別番号（先手 8、後手 16）を求める", "並び順に最初に一致する升を返す", "見つからなければ None を返す"],
#   "引数": {"tokens": "81 個の識別番号（SFEN の並び順）", "owner": "0（先手）または 1（後手）"},
#   "戻り値": {"square": "升の番号（0〜80）または None"}
# }
def find_king(tokens: List[int], owner: int) -> Optional[int]:
    king_token = piece_token("K", False) if owner == 0 else piece_token("k", False)
    for square, token in enumerate(tokens):
        if token == king_token:
            return square
    return None


# {
#   "責務": {"king_safety": "SFEN 1行から、先手と後手それぞれの玉の周囲の状態（観測値）を数える"},
#   "処理": ["盤面を識別番号の列にする", "各手番の玉の升を探す", "玉の8近傍の升を数える（味方の駒・覆われていない升・敵の駒）", "玉の前進段数（初期段からの距離）を求める", "玉が無い側は None にする"],
#   "引数": {"sfen": "SFEN 1行（盤面 手番 持ち駒 手数）"},
#   "戻り値": {"safety": "先手・後手をキーにした辞書。各値は玉が無ければ None、あれば shelter（味方の隣接数）・exposure（味方以外の隣接数）・enemy_contact（敵の隣接数）・advance（前進段数）"},
#   "エラー": {"不正なSFEN": "盤面が不正なら ValueError（parse_board に従う）"},
#   "補足": ["利きは計算しない（駒の動きの知識を使わない観測）", "exposure は盤外を含まない隣接数で数える", "advance は先手が 9段目（行 8）、後手が 1段目（行 0）から進んだ段数"]
# }
def king_safety(sfen: str) -> Dict[str, Optional[Dict[str, int]]]:
    tokens = parse_board(sfen.split(" ")[0])
    safety: Dict[str, Optional[Dict[str, int]]] = {}
    for owner, name in ((0, "black"), (1, "white")):
        square = find_king(tokens, owner)
        if square is None:
            safety[name] = None
            continue
        row, col = divmod(square, BOARD_FILES)
        shelter = exposure = enemy = 0
        for d_row, d_col in NEIGHBOR_OFFSETS:
            r, c = row + d_row, col + d_col
            if not (0 <= r < BOARD_RANKS and 0 <= c < BOARD_FILES):
                continue
            neighbor = tokens[r * BOARD_FILES + c]
            side = token_owner(neighbor)
            if side == owner:
                shelter += 1
            else:
                exposure += 1
            if side == 1 - owner:
                enemy += 1
        advance = (BOARD_RANKS - 1 - row) if owner == 0 else row
        safety[name] = {"shelter": shelter, "exposure": exposure, "enemy_contact": enemy, "advance": advance}
    return safety


# {
#   "責務": {"summarize_king_safety": "複数の局面の玉の観測値を、先手・後手ごとに平均して集計する"},
#   "処理": ["局面ごとに king_safety を求める", "玉がある局面だけを側ごとに足し合わせる", "件数で割って平均を出す", "玉が1件も無い側は None にする"],
#   "引数": {"sfens": "SFEN 1行の列"},
#   "戻り値": {"summary": "black・white をキーにした辞書。各値は件数（count）と shelter・exposure・enemy_contact・advance の平均、または None"}
# }
def summarize_king_safety(sfens: List[str]) -> Dict[str, Optional[Dict[str, float]]]:
    keys = ("shelter", "exposure", "enemy_contact", "advance")
    totals = {name: {k: 0.0 for k in keys} for name in ("black", "white")}
    counts = {name: 0 for name in ("black", "white")}
    for sfen in sfens:
        for name, values in king_safety(sfen).items():
            if values is None:
                continue
            counts[name] += 1
            for k in keys:
                totals[name][k] += values[k]
    summary: Dict[str, Optional[Dict[str, float]]] = {}
    for name in ("black", "white"):
        if counts[name] == 0:
            summary[name] = None
            continue
        entry: Dict[str, float] = {"count": float(counts[name])}
        for k in keys:
            entry[k] = totals[name][k] / counts[name]
        summary[name] = entry
    return summary
