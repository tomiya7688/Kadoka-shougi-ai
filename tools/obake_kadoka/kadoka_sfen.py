#!/usr/bin/env python3
"""SFEN の局面を、かどかが見る盤面（自分の向き・持ち駒）へ変換し、候補を USI の手に戻す。

Runtime の PlayerObservation は SFEN で届く。かどかは常に「自分が 1 段目へ向かって進む」向きで盤を見るため、後手番では盤を 180 度回して見る。
"""

from __future__ import annotations

from kadoka_core import BOARD_SIZE, HAND_LETTERS, KadokaError, square_name, parse_square

# SFEN の駒の記号（大文字が先手、小文字が後手）から、駒の種類へ変える表。
SFEN_KINDS = {"P": "pawn", "L": "lance", "N": "knight", "S": "silver", "G": "gold", "B": "bishop", "R": "rook", "K": "king"}
# 持ち駒の記号（大文字・小文字とも同じ表で引く）。
LETTER_TO_KIND = {letter: kind for kind, letter in HAND_LETTERS.items()}
# 手番の記号と、かどかから見た側の対応（b は先手、w は後手）。
SIDE_LETTERS = ("b", "w")


# {
#   "責務": {"parse_sfen": "SFEN を、かどかが見る盤面・持ち駒・手番に変える"},
#   "処理": ["空白区切りの先頭 3 項目（盤・手番・持ち駒）を取る", "手番が後手なら盤を 180 度回す", "駒の記号から種類と成りを読む", "持ち駒を側ごとの枚数にする"],
#   "引数": {"sfen": "SFEN の文字列（盤・手番・持ち駒の 3 項目以上）"},
#   "戻り値": {"parsed": "board（マス名から {side, kind, promoted} への辞書）・hand（側ごとの持ち駒）・side（手番 b か w）を持つ辞書"},
#   "副作用": {},
#   "エラー": {"KadokaError": "SFEN の形、段数、駒の記号、持ち駒の書式が不正なとき"},
#   "補足": "かどかの側（self）は手番側。盤の向きは手番側が 1 段目へ進む形に揃える"
# }
def parse_sfen(sfen: str) -> dict:
    if not isinstance(sfen, str):
        raise KadokaError("sfen は文字列で指定してください")
    fields = sfen.split()
    if len(fields) < 3:
        raise KadokaError(f"SFEN は盤・手番・持ち駒の 3 項目以上が必要です: {sfen!r}")
    rows, side, hand_text = fields[0].split("/"), fields[1], fields[2]
    if len(rows) != BOARD_SIZE or side not in SIDE_LETTERS:
        raise KadokaError(f"SFEN の盤の段数か手番が不正です: {sfen!r}")
    flip = side == "w"
    board: dict = {}
    for row_index, row in enumerate(rows):
        rank_no = row_index + 1
        file_no = BOARD_SIZE
        promoted = False
        for char in row:
            if char.isdigit():
                file_no -= int(char)
                continue
            if char == "+":
                promoted = True
                continue
            kind = SFEN_KINDS.get(char.upper())
            if kind is None or file_no < 1:
                raise KadokaError(f"SFEN の駒の記号が不正です: {char!r}")
            black = char.isupper()
            fs, rs = (BOARD_SIZE + 1 - file_no, BOARD_SIZE + 1 - rank_no) if flip else (file_no, rank_no)
            piece = {"side": "self" if black != flip else "enemy", "kind": kind}
            if promoted:
                piece["promoted"] = True
            board[square_name(fs, rs)] = piece
            promoted = False
            file_no -= 1
        if file_no != 0:
            raise KadokaError(f"SFEN の段の駒数が 9 にならない行があります: {row!r}")
    return {"board": board, "hand": _parse_hand(hand_text, flip), "side": side}


# {
#   "責務": {"_parse_hand": "SFEN の持ち駒の文字列を、側ごとの枚数の辞書にする"},
#   "処理": ["- なら空にする", "数字を枚数として読む（無ければ 1）", "記号から駒の種類を引く", "大文字・小文字から側を決める（回転時は入れ替える）"],
#   "引数": {"hand_text": "SFEN の持ち駒の項目", "flip": "盤を回したなら True"},
#   "戻り値": {"hand": "{self: {kind: count}, enemy: {kind: count}} の辞書（枚数 0 の種類は含めない）"},
#   "副作用": {},
#   "エラー": {"KadokaError": "持ち駒の記号が不正、または枚数の後に記号が無いとき"}
# }
def _parse_hand(hand_text: str, flip: bool) -> dict:
    hand: dict = {"self": {}, "enemy": {}}
    if hand_text == "-":
        return hand
    count_text = ""
    for char in hand_text:
        if char.isdigit():
            count_text += char
            continue
        kind = LETTER_TO_KIND.get(char.upper())
        if kind is None:
            raise KadokaError(f"SFEN の持ち駒の記号が不正です: {char!r}")
        count = int(count_text) if count_text else 1
        count_text = ""
        black = char.isupper()
        side = "self" if black != flip else "enemy"
        hand[side][kind] = hand[side].get(kind, 0) + count
    if count_text:
        raise KadokaError(f"SFEN の持ち駒の枚数の後に記号がありません: {hand_text!r}")
    return hand


# {
#   "責務": {"candidate_to_usi": "かどかの候補を、Runtime へ渡す USI の手（例 7g7f・7g7f+・P*5e）に戻す"},
#   "処理": ["後手番なら座標を 180 度回して元に戻す", "打ちなら「記号*マス」にする", "移動なら元と先のマスに、成りなら + を付ける"],
#   "引数": {"candidate": "KadokaPlayer.trace の候補（from・to・drop・promote を持つ）", "side": "手番 b か w（parse_sfen の side）"},
#   "戻り値": {"usi": "USI の手の文字列"},
#   "副作用": {},
#   "エラー": {"KadokaError": "手番が b・w のどちらでもないとき"}
# }
def candidate_to_usi(candidate: dict, side: str) -> str:
    if side not in SIDE_LETTERS:
        raise KadokaError(f"手番は b か w で指定してください: {side!r}")

    def to_usi_square(name: str) -> str:
        if side == "b":
            return name
        file_no, rank_no = parse_square(name)
        return square_name(BOARD_SIZE + 1 - file_no, BOARD_SIZE + 1 - rank_no)

    target = to_usi_square(candidate["to"])
    if candidate.get("drop"):
        return f"{HAND_LETTERS[candidate['piece']]}*{target}"
    suffix = "+" if candidate.get("promote") else ""
    return f"{to_usi_square(candidate['from'])}{target}{suffix}"
