"""山の上のプロペラスライム（Issue #399）の共有 feature schema（入力の面の並び）。

手番側から見た向きで 42 面の平坦な入力を作る。torch と局面の実体（#217）に依存しない。
"""

from __future__ import annotations

from typing import List, Mapping, Sequence, Tuple

from .propeller_modes import BOARD_PIECE_KINDS, BOARD_SQUARES, COLORS, FEATURE_CHANNELS, HAND_PIECE_KINDS


# {
#   "責務": {"orient_square": "手番側から見た向きのマス番号にする（後手番は 180 度回転）"},
#   "処理": ["マスと手番の範囲を検査する", "後手番なら 80 - マス にする"],
#   "引数": {"square": "マス 0〜80（筋 × 9 + 段）", "side_to_move": "0 が先手、1 が後手"},
#   "戻り値": {"square": "向きを揃えたマス"},
#   "エラー": {"ValueError": "マスか手番が範囲外"},
#   "補足": ["行動の索引を作る時も、出発と到達にこの変換を掛けて入力の向きと合わせる"]
# }
def orient_square(square: int, side_to_move: int) -> int:
    if not 0 <= square < BOARD_SQUARES:
        raise ValueError(f"マスは 0〜{BOARD_SQUARES - 1} の範囲です: {square}")
    if side_to_move not in (0, 1):
        raise ValueError(f"手番は 0 か 1 です: {side_to_move}")
    return square if side_to_move == 0 else BOARD_SQUARES - 1 - square


# {
#   "責務": {"encode_features": "局面を FEATURE_CHANNELS × 81 の平坦な入力にする"},
#   "処理": [
#     "面 0〜13 は手番側の盤上の駒、14〜27 は相手の盤上の駒（駒種順は歩 香 桂 銀 金 角 飛 玉 と 成香 成桂 成銀 馬 龍）",
#     "面 28〜34 は手番側の持ち駒、35〜41 は相手の持ち駒。枚数をマス全体に入れる",
#     "マスは手番側の向きに揃える"
#   ],
#   "引数": {"board": "マスから (持ち主 0/1, 駒種 0〜13) への写像", "hands": "持ち主 0/1 ごとの 7 種の枚数", "side_to_move": "手番 0/1"},
#   "戻り値": {"features": "長さ 42 × 81 の実数の列（面 × 81 + マス の順）"},
#   "エラー": {"ValueError": "マス・持ち主・駒種・持ち駒の形や枚数が不正"}
# }
def encode_features(
    board: Mapping[int, Tuple[int, int]], hands: Sequence[Sequence[int]], side_to_move: int
) -> List[float]:
    if len(hands) != COLORS or any(len(h) != HAND_PIECE_KINDS or min(h) < 0 for h in hands):
        raise ValueError("持ち駒は先後それぞれ 7 種の 0 以上の枚数です")
    orient_square(0, side_to_move)
    features = [0.0] * (FEATURE_CHANNELS * BOARD_SQUARES)
    for square, (owner, kind) in board.items():
        if owner not in (0, 1) or not 0 <= kind < BOARD_PIECE_KINDS:
            raise ValueError(f"持ち主か駒種が範囲外です: {owner}, {kind}")
        plane = kind + (0 if owner == side_to_move else BOARD_PIECE_KINDS)
        features[plane * BOARD_SQUARES + orient_square(square, side_to_move)] = 1.0
    for offset, owner in enumerate((side_to_move, 1 - side_to_move)):
        for kind, count in enumerate(hands[owner]):
            start = (BOARD_PIECE_KINDS * COLORS + offset * HAND_PIECE_KINDS + kind) * BOARD_SQUARES
            features[start : start + BOARD_SQUARES] = [float(count)] * BOARD_SQUARES
    return features
