"""自分のリーグの対局棋譜から、ユナの教師サンプルを作る（Issue #316）。

棋譜は tools/usi_match の games.jsonl（自分のリーグの個体同士の対局だけ）を読みます。
各局面の生徒の入力（DEPLOY）と、特権教師の target（Kadoka 探索の 2 深さの合議と局の結果）を作ります。
"""

from __future__ import annotations

from typing import Any, Dict, List, Optional, Sequence

import numpy as np
import shogi

from privileged_distill.dataset import TeacherSample, make_metadata
from privileged_distill.teacher import RichTarget, TeacherCommittee

from .config import yuna_schema
from .kadoka_teacher import KadokaSearchExpert, TeacherState
from .pipeline import LEAGUE_PREFIX
from .shogi_codec import encode_features, replay_moves

TEACHER_ID = "kadoka_committee_v1"
# 合議の計算量の上限（専門家のコストは 1 ずつなので、十分に大きい値にする）
COMMITTEE_UNITS = 1e12


# {
#   "責務": {"outcome_for_side": "局の結果を、指す直前の手番から見た値にする"},
#   "処理": ["引き分けは 0", "勝った側の手番なら 1、負けた側なら -1"],
#   "引数": {"result": "a_win・b_win・draw", "a_is_black": "a 側が先手か", "turn_is_black": "今の手番が先手か"},
#   "戻り値": {"outcome": "-1 から 1 の値"}
# }
def outcome_for_side(result: str, a_is_black: bool, turn_is_black: bool) -> float:
    if result == "draw":
        return 0.0
    if result not in ("a_win", "b_win"):
        raise ValueError(f"未知の結果です: {result}")
    winner_is_black = a_is_black if result == "a_win" else (not a_is_black)
    return 1.0 if winner_is_black == turn_is_black else -1.0


# {
#   "責務": {"material_balance": "局面の駒割（先手の持ち駒と盤上の駒の価値から後手を引いた値）を求める"},
#   "処理": ["盤上の各駒を基本の駒の価値で数える（成駒は基本の駒と同じ価値。近似 #316）", "持ち駒を同じ価値で数える", "先手の合計から後手の合計を引く"],
#   "引数": {"board": "python-shogi の局面"},
#   "戻り値": {"balance": "先手から見た駒割（正なら先手が優勢）"}
# }
PIECE_VALUES = {
    shogi.PAWN: 1,
    shogi.LANCE: 3,
    shogi.KNIGHT: 3,
    shogi.SILVER: 5,
    shogi.GOLD: 6,
    shogi.BISHOP: 8,
    shogi.ROOK: 10,
}


def material_balance(board: shogi.Board) -> int:
    total = 0
    for square in shogi.SQUARES:
        piece = board.piece_at(square)
        if piece is None or piece.piece_type == shogi.KING:
            continue
        value = PIECE_VALUES[piece.piece_type if piece.piece_type < shogi.PROM_PAWN else _demote(piece.piece_type)]
        total += value if piece.color == shogi.BLACK else -value
    for color, sign in ((shogi.BLACK, 1), (shogi.WHITE, -1)):
        for piece_type, count in board.pieces_in_hand[color].items():
            total += sign * PIECE_VALUES.get(piece_type, 0) * count
    return total


def _demote(piece_type: int) -> int:
    return {shogi.PROM_PAWN: shogi.PAWN, shogi.PROM_LANCE: shogi.LANCE, shogi.PROM_KNIGHT: shogi.KNIGHT,
            shogi.PROM_SILVER: shogi.SILVER, shogi.PROM_BISHOP: shogi.BISHOP, shogi.PROM_ROOK: shogi.ROOK}[piece_type]


# {
#   "責務": {"adjudicated_result": "手数上限で終わった局を駒割で裁定し、価値の結果（a_win・b_win・draw）にする"},
#   "処理": ["結果が draw で理由が max_plies の局だけ、最終局面の駒割を見る", "駒割が正なら先手、負なら後手の勝ちとして a 側の結果に直す", "0 なら draw のまま"],
#   "引数": {"rec": "games.jsonl の 1 局", "final_board": "最後の局面", "adjudicate": "裁定するか（既定は真）"},
#   "戻り値": {"result": "a_win・b_win・draw"},
#   "補足": "裁定は価値の教師と特権の結果だけに使い、ゲートの勝敗集計は生の結果のまま（Issue #316）"
# }
def adjudicated_result(rec: Dict[str, Any], final_board: shogi.Board, adjudicate: bool = True) -> str:
    result = rec["result"]
    if not adjudicate or result != "draw" or rec.get("reason") != "max_plies":
        return result
    balance = material_balance(final_board)
    if balance == 0:
        return "draw"
    black_is_better = balance > 0
    return "a_win" if black_is_better == bool(rec["a_is_black"]) else "b_win"


# {
#   "責務": {"samples_from_games": "棋譜の各局面を教師サンプルにする（自分のリーグの棋譜だけを受ける）"},
#   "処理": [
#     "棋譜を平手から再生し、各局面の前で生徒の入力と教師 target を作る",
#     "教師 target は合議（RichTarget）、価値は局の結果、特権の記録は各専門家の最善手と不一致",
#     "metadata の provenance を自分のリーグの ID にする"
#   ],
#   "引数": {"games": "games.jsonl の記録の列", "own_league_id": "自分のリーグの ID", "experts": "KadokaSearchExpert の列", "max_plies": "各局の先頭からこの手数までを使う（省略時は全部）", "adjudicate": "手数上限の局を駒割で裁定して価値に使うか（既定は真。Issue #316）"},
#   "戻り値": {"samples": "TeacherSample の列"},
#   "エラー": {"ValueError": "棋譜が不正、または合法でない手がある"}
# }
def samples_from_games(
    games: Sequence[Dict[str, Any]],
    own_league_id: str,
    experts: Sequence[KadokaSearchExpert],
    max_plies: Optional[int] = None,
    adjudicate: bool = True,
) -> List[TeacherSample]:
    schema = yuna_schema()
    committee = TeacherCommittee(list(experts), units=COMMITTEE_UNITS)
    samples: List[TeacherSample] = []
    for rec in games:
        usi_moves = list(rec["moves"])
        a_is_black = bool(rec["a_is_black"])
        steps, final_board = replay_moves(usi_moves)
        result = adjudicated_result(rec, final_board, adjudicate)
        history: List[int] = []
        for ply, (board, move, idx) in enumerate(steps):
            if max_plies is not None and ply >= max_plies:
                break
            outcome = outcome_for_side(result, a_is_black, board.turn == shogi.BLACK)
            state = TeacherState(moves=usi_moves[:ply], board=board, outcome=outcome)
            target: RichTarget = committee.evaluate(state)
            deploy = encode_features(board, history, ply)
            privileged = {
                "teacher_search_tree": np.asarray([e.last_best for e in experts], dtype=np.int64),
                "expert_outputs": np.asarray([target.teacher_disagreement, target.teacher_confidence], dtype=np.float32),
                "game_result": np.asarray([outcome], dtype=np.float32),
            }
            metadata = make_metadata(
                schema_version=schema.version,
                teacher_id=TEACHER_ID,
                teacher_compute=target.compute_units,
                provenance=LEAGUE_PREFIX + own_league_id,
            )
            samples.append(TeacherSample(deploy=deploy, privileged=privileged, target=target, metadata=metadata))
            history.append(idx)
    return samples


__all__ = ["TEACHER_ID", "adjudicated_result", "material_balance", "outcome_for_side", "samples_from_games"]
