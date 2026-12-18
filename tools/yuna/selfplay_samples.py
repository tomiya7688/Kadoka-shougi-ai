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
#   "責務": {"samples_from_games": "棋譜の各局面を教師サンプルにする（自分のリーグの棋譜だけを受ける）"},
#   "処理": [
#     "棋譜を平手から再生し、各局面の前で生徒の入力と教師 target を作る",
#     "教師 target は合議（RichTarget）、価値は局の結果、特権の記録は各専門家の最善手と不一致",
#     "metadata の provenance を自分のリーグの ID にする"
#   ],
#   "引数": {"games": "games.jsonl の記録の列", "own_league_id": "自分のリーグの ID", "experts": "KadokaSearchExpert の列", "max_plies": "各局の先頭からこの手数までを使う（省略時は全部）"},
#   "戻り値": {"samples": "TeacherSample の列"},
#   "エラー": {"ValueError": "棋譜が不正、または合法でない手がある"}
# }
def samples_from_games(
    games: Sequence[Dict[str, Any]],
    own_league_id: str,
    experts: Sequence[KadokaSearchExpert],
    max_plies: Optional[int] = None,
) -> List[TeacherSample]:
    schema = yuna_schema()
    committee = TeacherCommittee(list(experts), units=COMMITTEE_UNITS)
    samples: List[TeacherSample] = []
    for rec in games:
        usi_moves = list(rec["moves"])
        a_is_black = bool(rec["a_is_black"])
        steps, _ = replay_moves(usi_moves)
        history: List[int] = []
        for ply, (board, move, idx) in enumerate(steps):
            if max_plies is not None and ply >= max_plies:
                break
            outcome = outcome_for_side(rec["result"], a_is_black, board.turn == shogi.BLACK)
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


__all__ = ["TEACHER_ID", "outcome_for_side", "samples_from_games"]
