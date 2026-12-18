"""ユナの将棋の入出力: 局面を生徒の入力に、指し手を方策の添字に変換する（Issue #316）。

方策の添字は「元の升 × 移動先の升」（通常手）、「同・成り」、「持ち駒の種類 × 打つ升」（打ち）の 3 種類を並べたものです。
入力は盤面の駒の配置（先後・駒の種類・成りを 42 枚の平面）、合法手の 0/1 マスク、直前の指し手の履歴、残りの時間（手数の割合）です。
将棋の合法手は python-shogi で作り、盤面の規則と合わせて使います。
"""

from __future__ import annotations

from typing import Dict, List, Sequence

import numpy as np
import shogi

# 通常手（81 × 81）、成り（81 × 81）、打ち（7 種 × 81）を並べた方策の次元
PROMOTE_OFFSET = 81 * 81
DROP_OFFSET = 2 * 81 * 81
POLICY_DIM = DROP_OFFSET + 7 * 81
# 盤面の平面数: 先後 × 駒の種類 14（成りを含む）= 28、持ち駒の種類 7 × 先後 2 = 14
BOARD_PLANES = 42
BOARD_DIM = BOARD_PLANES * 81
# 直前の指し手の履歴の長さ
HISTORY_LEN = 8
# 時間の割合の分母（手数の上限。対局の max_plies と同じ既定値 320）
MAX_PLIES_FEATURE = 320
N_IN = BOARD_DIM + POLICY_DIM + HISTORY_LEN + 1


# {
#   "責務": {"move_index": "指し手を方策の添字にする"},
#   "処理": ["打ちは持ち駒の種類と打つ升で、成りは通常手に成りの添字を足して求める"],
#   "引数": {"move": "python-shogi の Move"},
#   "戻り値": {"index": "0 から POLICY_DIM - 1 の添字"}
# }
def move_index(move: shogi.Move) -> int:
    if move.drop_piece_type is not None:
        return DROP_OFFSET + (int(move.drop_piece_type) - 1) * 81 + int(move.to_square)
    base = int(move.from_square) * 81 + int(move.to_square)
    return base + (PROMOTE_OFFSET if move.promotion else 0)


# {
#   "責務": {"legal_index_map": "局面の合法手を添字と指し手の辞書にする"},
#   "処理": ["合法手を列挙し、添字を鍵にして辞書へ入れる"],
#   "引数": {"board": "python-shogi の Board"},
#   "戻り値": {"moves": "添字から Move への辞書"}
# }
def legal_index_map(board: shogi.Board) -> Dict[int, shogi.Move]:
    return {move_index(m): m for m in board.legal_moves}


# {
#   "責務": {"board_planes": "盤面と持ち駒を 42 枚の平面（flat）にする"},
#   "処理": ["先後・駒の種類ごとに駒のある升を 1 にする", "持ち駒は枚数を 18 で割った値を全升に入れる"],
#   "引数": {"board": "python-shogi の Board"},
#   "戻り値": {"planes": "長さ BOARD_DIM の float32 の配列"}
# }
def board_planes(board: shogi.Board) -> np.ndarray:
    planes = np.zeros((BOARD_PLANES, 81), dtype=np.float32)
    for sq in range(81):
        piece = board.piece_at(sq)
        if piece is None:
            continue
        planes[int(piece.color) * 14 + (int(piece.piece_type) - 1), sq] = 1.0
    for color in (shogi.BLACK, shogi.WHITE):
        for pt in range(1, 8):
            count = board.pieces_in_hand[int(color)].get(pt, 0)
            planes[28 + int(color) * 7 + (pt - 1), :] = float(count) / 18.0
    return planes.reshape(-1)


# {
#   "責務": {"encode_features": "局面と履歴から生徒の入力（DEPLOY 項目）の辞書を作る"},
#   "処理": [
#     "盤面の平面、合法手のマスク（POLICY_DIM）、直前の指し手の添字（正規化）、残り時間の割合を作る",
#     "履歴は直近 HISTORY_LEN 手を古い順に並べ、足りない分は 0 で埋める"
#   ],
#   "引数": {"board": "python-shogi の Board", "history": "これまでの指し手の添字の列", "ply": "手数（0 始まり）"},
#   "戻り値": {"features": "board_planes・legal_mask・move_history・time_budget を持つ辞書（float32）"}
# }
def encode_features(board: shogi.Board, history: Sequence[int], ply: int) -> Dict[str, np.ndarray]:
    mask = np.zeros(POLICY_DIM, dtype=np.float32)
    for idx in legal_index_map(board):
        mask[idx] = 1.0
    recent = list(history)[-HISTORY_LEN:]
    hist = np.zeros(HISTORY_LEN, dtype=np.float32)
    if recent:
        hist[HISTORY_LEN - len(recent):] = np.asarray(recent, dtype=np.float32) / float(POLICY_DIM)
    remaining = max(0.0, 1.0 - float(ply) / float(MAX_PLIES_FEATURE))
    return {
        "board_planes": board_planes(board).astype(np.float32),
        "legal_mask": mask,
        "move_history": hist,
        "time_budget": np.asarray([remaining], dtype=np.float32),
    }


# {
#   "責務": {"replay_moves": "USI の指し手の列を平手から適用し、各手の前の局面と添字を返す"},
#   "処理": ["平手の Board から 1 手ずつ適用し、適用前の局面と指し手の添字を記録する", "合法でない手は ValueError"],
#   "引数": {"usi_moves": "USI 形式の指し手の列"},
#   "戻り値": {"steps": "(適用前の Board のコピー, 指し手 Move, 添字) の列", "final": "最後の Board"},
#   "エラー": {"ValueError": "合法でない指し手がある"}
# }
def replay_moves(usi_moves: Sequence[str]) -> tuple:
    board = shogi.Board()
    steps: List[tuple] = []
    for text in usi_moves:
        move = shogi.Move.from_usi(text)
        if move not in board.legal_moves:
            raise ValueError(f"合法でない指し手です: {text}")
        steps.append((shogi.Board(board.sfen()), move, move_index(move)))
        board.push(move)
    return steps, board


__all__ = [
    "POLICY_DIM",
    "BOARD_DIM",
    "N_IN",
    "move_index",
    "legal_index_map",
    "board_planes",
    "encode_features",
    "replay_moves",
]
