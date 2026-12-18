#!/usr/bin/env python3
"""まるの信念（Maru score）と強いエンジンの評価の差（gap）を分析する。

強いエンジンによる relabel（Issue #8）の結果を入力にする。relabel の出力形式は #8 で未確定のため、
この関数は (手の key, 評価値 cp) の対応だけを受け取る（Issue #203 の完了条件 12 は部分）。
"""

from __future__ import annotations

from typing import Optional

# 大悪手とみなす評価差（センチポーン）。#203 の仮値。実測と #8 の決定後に定める。
HARD_NEGATIVE_CP_GAP = 300  # #203 仮値（#8 の relabel 基準が決まるまで）


# {
#   "責務": {"belief_gap_report": "まるの最上位の手と、強いエンジンの評価の差を手ごとに並べる"},
#   "処理": [
#     "まるの total の高い順（同点は生成順）に順位を付ける",
#     "評価 cp の高い順に順位を付ける（評価の無い手は対象外）",
#     "まるの最上位の手が評価の最善より cp_gap 以上悪ければ hard_negative とする"
#   ],
#   "引数": {
#     "traces": "maru_decision の traces（move・total・order を持つ）",
#     "teacher_cp": "手の key から評価値（cp、手番側の視点）への辞書",
#     "cp_gap": "hard_negative と判定する評価差（cp）"
#   },
#   "戻り値": {
#     "moves": "手ごとの maru_rank・teacher_rank・teacher_cp の配列",
#     "hard_negative": "まるの最上位の手が大悪手なら True",
#     "top_move": "まるの最上位の手の key",
#     "teacher_best_cp": "評価の最善の cp（評価の無いときは None）"
#   },
#   "エラー": {"ValueError": "cp_gap が負のとき"}
# }
def belief_gap_report(traces: list[dict], teacher_cp: dict, cp_gap: int = HARD_NEGATIVE_CP_GAP) -> dict:
    if cp_gap < 0:
        raise ValueError("cp_gap は 0 以上で指定してください")
    ranked = sorted(traces, key=lambda t: (-t["total"], t["order"]))
    maru_rank = {t["move"]: index for index, t in enumerate(ranked)}
    scored = [key for key in teacher_cp if key in maru_rank]
    scored.sort(key=lambda key: (-teacher_cp[key], maru_rank[key]))
    teacher_rank = {key: index for index, key in enumerate(scored)}
    moves = []
    for trace in ranked:
        key = trace["move"]
        moves.append(
            {
                "move": key,
                "maru_rank": maru_rank[key],
                "teacher_rank": teacher_rank.get(key),
                "teacher_cp": teacher_cp.get(key),
            }
        )
    top_move = ranked[0]["move"] if ranked else None
    best_cp: Optional[int] = teacher_cp[scored[0]] if scored else None
    hard = False
    if top_move is not None and best_cp is not None and top_move in teacher_cp:
        hard = best_cp - teacher_cp[top_move] >= cp_gap
    return {
        "moves": moves,
        "hard_negative": hard,
        "top_move": top_move,
        "teacher_best_cp": best_cp,
    }
