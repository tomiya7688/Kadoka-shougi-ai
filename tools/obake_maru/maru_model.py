#!/usr/bin/env python3
"""おばけ まる（obake-maru）の盤面モデル、不完全な移動知識、候補生成、設定をまとめる。

Core の合法手生成器は使わない。まる自身の不完全な知識から候補を作り、合法性は外部の判定関数に任せる（Issue #203）。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Optional

# アルゴリズムと設定の版。同じ版・設定・局面・seed なら同じ提案列になる（Issue #203）。
ALGORITHM_VERSION = "obake-maru-v1-draft"
CONFIG_VERSION = "obake-maru-config-v1-draft"
ENGINE_NAME = "obake-maru"

# 盤の大きさ（筋・段は 1 から 9）。
BOARD_SIZE = 9
# 駒の種類（玉を含む）。
PIECE_TYPES = ("P", "L", "N", "S", "G", "B", "R", "K")
# 持ち駒にできる種類（玉は持ち駒にできない）。
HAND_TYPES = ("P", "L", "N", "S", "G", "B", "R")
# 成れる種類（金と玉は成らない。この版では成駒を扱わない）。
PROMOTABLE_TYPES = ("P", "L", "N", "S", "B", "R")
SIDES = ("black", "white")


# {
#   "責務": {"Move": "まるが提案する手（盤上の移動または持ち駒の打ち）を表す不変の値"},
#   "フィールド": {
#     "source": "移動元の (筋, 段)。打ちのときは None",
#     "target": "移動先の (筋, 段)",
#     "drop": "打つ駒の種類。移動のときは None",
#     "promote": "成るかどうか"
#   },
#   "補足": ["値の比較と辞書キーに使えるよう frozen にする"]
# }
@dataclass(frozen=True)
class Move:
    source: Optional[tuple[int, int]]
    target: tuple[int, int]
    drop: Optional[str]
    promote: bool


# {
#   "責務": {"MaruPosition": "観測できる盤面・持ち駒・手番を表す。まるの判断の入力であり、判定によって書き換えない"},
#   "フィールド": {
#     "cells": "(筋, 段) から (駒の種類, 側) への辞書。空マスは含めない",
#     "hands": "側から駒の種類ごとの枚数への辞書",
#     "side_to_move": "手番の側（black または white）",
#     "terminal": "終局済みかどうか"
#   },
#   "補足": ["先手は段が小さくなる方向へ進む", "copy で複製し、元の局面を変えない"]
# }
@dataclass
class MaruPosition:
    cells: dict
    hands: dict
    side_to_move: str
    terminal: bool = False

    # {
    #   "責務": {"copy": "局面を深く複製する"},
    #   "処理": ["盤面の辞書を複製する", "持ち駒の辞書を複製する"],
    #   "戻り値": {"position": "複製した局面"},
    #   "副作用": {}
    # }
    def copy(self) -> "MaruPosition":
        hands = {side: dict(counts) for side, counts in self.hands.items()}
        return MaruPosition(dict(self.cells), hands, self.side_to_move, self.terminal)

    # {
    #   "責務": {"key": "局面を同一性の文字列にする（手数は含めない）"},
    #   "処理": ["盤面を筋と段の順に並べる", "持ち駒を側と種類の順に並べる", "手番を末尾に付ける"],
    #   "戻り値": {"key": "局面を表す文字列"},
    #   "補足": ["Thought Trace・rejected action・seed の参照キーに使う"]
    # }
    def key(self) -> str:
        cells = ";".join(
            f"{f}{r}{piece}{side}" for (f, r), (piece, side) in sorted(self.cells.items())
        )
        hands = ";".join(
            f"{side}:{kind}{count}"
            for side in SIDES
            for kind, count in sorted(self.hands.get(side, {}).items())
            if count > 0
        )
        return f"{cells}|{hands}|{self.side_to_move}"


# {
#   "責務": {"MaruConfig": "まるの固定パラメータと予算を表す。初期値は設定として扱い、学習で更新しない"},
#   "フィールド": {
#     "budget_steps": "1 手の思考予算（step）。単位と既定値は #203 で未確定",
#     "score_step_cost": "候補 1 件を評価するときの消費 step。#203 の仮値",
#     "fruit_fire_permille": "1 手で Fruit Thought が発火する千分率。#203 の仮値",
#     "fruit_costs": "Fruit Thought の種類ごとの消費 step。#203 の仮値",
#     "noise_amplitude_milli": "maru_intuition（seed 付き揺らぎ）の振れ幅の千分率。#203 の仮値",
#     "max_retries": "Core 拒否後に再試行する上限回数。#203 の仮値",
#     "capture_bonus": "駒を取れる手への加点。駒種に依らない。#203 の仮値",
#     "promotion_bonus": "成る手への加点。#203 の仮値",
#     "attack_bonus": "敵駒に隣接するマスへの加点。#203 の仮値",
#     "forward_bonus": "敵陣の方向へ進む手への加点。#203 の仮値",
#     "abundance_per_piece": "盤上の同種の駒 1 枚あたりの加点。#203 の仮値",
#     "scarcity_bonus": "盤上に 1 枚しか見えない駒への加点。#203 の仮値",
#     "king_pressure_bonus": "敵玉に隣接するマスへの加点。#203 の仮値",
#     "self_loss_penalty": "取られそうな（敵駒に隣接する）マスへの減点。負の値。#203 の仮値"
#   },
#   "補足": ["駒の価値表は持たない（Issue #203 の非目標）"]
# }
@dataclass(frozen=True)
class MaruConfig:
    budget_steps: int = 100  # #203 仮値（予算単位は未確定）
    score_step_cost: int = 1  # #203 仮値
    fruit_fire_permille: int = 300  # #203 仮値
    fruit_costs: tuple = (
        ("fruit.apple", 14),
        ("fruit.pear", 17),
        ("fruit.compare", 11),
    )  # #203 仮値
    noise_amplitude_milli: int = 200  # #203 仮値
    max_retries: int = 30  # #203 仮値。3 では上限到達が約 5% になり対局が resign で終わるため 30 にした（実測後に定める）
    capture_bonus: float = 1.0  # #203 仮値
    promotion_bonus: float = 0.2  # #203 仮値
    attack_bonus: float = 0.3  # #203 仮値
    forward_bonus: float = 0.1  # #203 仮値
    abundance_per_piece: float = 0.05  # #203 仮値
    scarcity_bonus: float = 0.1  # #203 仮値
    king_pressure_bonus: float = 0.3  # #203 仮値
    self_loss_penalty: float = -0.2  # #203 仮値


# まるが信じている移動知識。(dx, dy) の dy は「前進を正」とする。
# 桂馬は誤った知識（真っすぐ2マス跳ぶ）で持つ。これにより意図的な違法手が出る（Issue #203）。
# {
#   "責務": {"MARU_KNOWLEDGE": "まるが持つ不完全な移動知識の表。種類ごとに一歩移動と滑り移動の方向を持つ"},
#   "補足": ["桂馬は誤った知識。玉・金・銀の全方向は正しく持つ", "成駒の動きは持たない"]
# }
MARU_KNOWLEDGE = {
    "P": {"steps": [(0, 1)], "slides": []},
    "L": {"steps": [], "slides": [(0, 1)]},
    "N": {"steps": [(0, 2)], "slides": []},
    "S": {"steps": [(-1, 1), (0, 1), (1, 1), (-1, -1), (1, -1)], "slides": []},
    "G": {"steps": [(-1, 1), (0, 1), (1, 1), (-1, 0), (1, 0), (0, -1)], "slides": []},
    "B": {"steps": [], "slides": [(1, 1), (-1, 1), (1, -1), (-1, -1)]},
    "R": {"steps": [], "slides": [(0, 1), (0, -1), (1, 0), (-1, 0)]},
    "K": {
        "steps": [(-1, 1), (0, 1), (1, 1), (-1, 0), (1, 0), (-1, -1), (0, -1), (1, -1)],
        "slides": [],
    },
}


# {
#   "責務": {"on_board": "マス番号が盤の中にあるかを判定する"},
#   "処理": ["筋と段が 1 から 9 の範囲にあるか見る"],
#   "引数": {"square": "(筋, 段) の組"},
#   "戻り値": {"inside": "盤の中なら True"}
# }
def on_board(square: tuple[int, int]) -> bool:
    f, r = square
    return 1 <= f <= BOARD_SIZE and 1 <= r <= BOARD_SIZE


# {
#   "責務": {"forward_sign": "側ごとに段の増える向きの符号を返す。先手は段が減る向きが前進"},
#   "処理": ["black なら -1、white なら +1 を返す"],
#   "引数": {"side": "black または white"},
#   "戻り値": {"sign": "段の差分に掛ける符号"}
# }
def forward_sign(side: str) -> int:
    return -1 if side == "black" else 1


# {
#   "責務": {"board_step": "前進を正とする (dx, dy) を盤上の差分へ変換する"},
#   "処理": ["dy に側の前進符号を掛ける"],
#   "引数": {"side": "手番の側", "vector": "(dx, dy) で dy は前進を正とする"},
#   "戻り値": {"delta": "盤上の (筋の差, 段の差)"}
# }
def board_step(side: str, vector: tuple[int, int]) -> tuple[int, int]:
    dx, dy = vector
    return dx, dy * forward_sign(side)


# {
#   "責務": {"count_on_board": "盤上にある側の同種の駒の枚数を数える（持ち駒は含めない）"},
#   "処理": ["盤のマスを走査する", "側と種類が一致するものを数える"],
#   "引数": {"position": "観測した局面", "side": "数える側", "piece": "駒の種類"},
#   "戻り値": {"count": "盤上の枚数"}
# }
def count_on_board(position: MaruPosition, side: str, piece: str) -> int:
    return sum(1 for (p, s) in position.cells.values() if p == piece and s == side)


# {
#   "責務": {"move_key": "手を比較・記録・seed に使える文字列にする"},
#   "処理": ["移動元（打ちなら drop）、移動先、成りの有無を連結する"],
#   "引数": {"move": "文字列にする手"},
#   "戻り値": {"key": "手を表す文字列"}
# }
def move_key(move: Move) -> str:
    if move.source is None:
        head = f"drop:{move.drop}"
    else:
        head = f"{move.source[0]}{move.source[1]}"
    promo = "+" if move.promote else ""
    return f"{head}-{move.target[0]}{move.target[1]}{promo}"


# {
#   "責務": {"generate_candidates": "まるの不完全な知識だけで、観測局面から候補手の列を作る（合法手生成器は使わない）"},
#   "処理": [
#     "手番の側の駒を筋と段の順に並べる",
#     "各駒について、知っている一歩と滑りの移動先を作る（自駒のマスは除く）",
#     "敵陣に入る手は成りの候補も作る",
#     "持ち駒は、空いている全マスへの打ちを作る（打ち歩の制限は知らない）"
#   ],
#   "引数": {"position": "観測した局面"},
#   "戻り値": {"moves": "生成順が固定された候補手の配列"},
#   "補足": ["生成順が結果の同点判定に使われる", "違法手を含むことを許容する（Issue #203）"]
# }
def generate_candidates(position: MaruPosition) -> list[Move]:
    side = position.side_to_move
    moves: list[Move] = []
    # 盤上の自駒を、筋と段の順に処理して順序を固定する。
    own = sorted((sq, piece) for sq, (piece, owner) in position.cells.items() if owner == side)
    for (f, r), piece in own:
        know = MARU_KNOWLEDGE[piece]
        targets: list[tuple[int, int]] = []
        for vector in know["steps"]:
            dx, dy = board_step(side, vector)
            targets.append((f + dx, r + dy))
        for vector in know["slides"]:
            dx, dy = board_step(side, vector)
            x, y = f + dx, r + dy
            while on_board((x, y)):
                occupant = position.cells.get((x, y))
                if occupant is not None and occupant[1] == side:
                    break
                targets.append((x, y))
                if occupant is not None:
                    break
                x, y = x + dx, y + dy
        for target in targets:
            if not on_board(target):
                continue
            occupant = position.cells.get(target)
            if occupant is not None and occupant[1] == side:
                continue
            moves.append(Move((f, r), target, None, False))
            if piece in PROMOTABLE_TYPES and in_promotion_zone(side, (f, r), target):
                moves.append(Move((f, r), target, None, True))
    # 持ち駒は、空いている全マスへの打ちを作る（打ち歩詰め等の制限は知らない）。
    hand = position.hands.get(side, {})
    for kind in HAND_TYPES:
        if hand.get(kind, 0) <= 0:
            continue
        for f in range(1, BOARD_SIZE + 1):
            for r in range(1, BOARD_SIZE + 1):
                if (f, r) not in position.cells:
                    moves.append(Move(None, (f, r), kind, False))
    return moves


# {
#   "責務": {"in_promotion_zone": "手の始点か終点が敵陣（成れる段）に入るかを判定する"},
#   "処理": ["先手は 1 から 3 段、後手は 7 から 9 段を敵陣とみなす", "始点か終点のどちらかが敵陣なら True"],
#   "引数": {"side": "手番の側", "source": "移動元", "target": "移動先"},
#   "戻り値": {"zone": "成れる手なら True"}
# }
def in_promotion_zone(side: str, source: tuple[int, int], target: tuple[int, int]) -> bool:
    def inside(square: tuple[int, int]) -> bool:
        rank = square[1]
        return rank <= 3 if side == "black" else rank >= 7

    return inside(source) or inside(target)


# {
#   "責務": {"apply_move": "合法と判定された手を局面の複製へ適用する。元の局面は変えない"},
#   "処理": [
#     "局面を複製する",
#     "打ちなら持ち駒を1枚減らす",
#     "移動なら移動元を空け、取る駒があれば自分の持ち駒へ入れる",
#     "成りなら成らない駒の種類のまま置く（成駒は扱わない）",
#     "手番を入れ替える"
#   ],
#   "引数": {"position": "適用前の局面", "move": "適用する手"},
#   "戻り値": {"next": "適用後の局面の複製"},
#   "副作用": {}
# }
def apply_move(position: MaruPosition, move: Move) -> MaruPosition:
    side = position.side_to_move
    nxt = position.copy()
    if move.source is None:
        # 持ち駒を1枚減らして盤へ置く。
        nxt.hands[side][move.drop] = nxt.hands[side].get(move.drop, 0) - 1
        nxt.cells[move.target] = (move.drop, side)
    else:
        piece, _owner = nxt.cells.pop(move.source)
        captured = nxt.cells.get(move.target)
        if captured is not None:
            # 取った駒は、手番の側の持ち駒へ入れる（成りは解除する前提）。
            kind = captured[0]
            nxt.hands[side][kind] = nxt.hands[side].get(kind, 0) + 1
        nxt.cells[move.target] = (piece, side)
    nxt.side_to_move = "white" if side == "black" else "black"
    return nxt
