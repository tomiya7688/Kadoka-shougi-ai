#!/usr/bin/env python3
"""おばけ まるの由来つき記録（raw の決定記録と拒否記録）を作る。

記録は canonical な合法棋譜へ混ぜない。raw の記録と、後で再評価した派生データを区別する（Issue #203）。
TrainingRecord（Issue #6）への統合は未実装のため、この形式は暫定の JSON 行とする。
"""

from __future__ import annotations

from typing import Optional

# 決定記録の版。値を変えるときは版を上げる。
DECISION_SCHEMA = "obake_maru.decision_record.v1"
# 拒否記録の版。
REJECTED_SCHEMA = "obake_maru.rejected_action.v1"
# raw（まる由来のまま）の流れ。派生データ（relabel 後）は別の流れ名にする。
STREAM_RAW = "maru_raw"


# {
#   "責務": {"ply_of_sfen": "SFEN の手数（4 項目目）を読む。読めなければ None"},
#   "処理": ["空白で分けた 4 項目目を整数にする", "失敗したら None"],
#   "引数": {"sfen": "Core の SFEN"},
#   "戻り値": {"ply": "手数。読めなければ None"}
# }
def ply_of_sfen(sfen: str) -> Optional[int]:
    parts = sfen.split(" ")
    if len(parts) < 4:
        return None
    try:
        return int(parts[3])
    except ValueError:
        return None


# {
#   "責務": {"decision_record": "まるの1手の決定結果を、由来つきの JSON 化できる記録にする"},
#   "処理": [
#     "局面 SFEN と手数、版・seed を由来として入れる",
#     "提案（accepted・category・retry_index）と Thought Trace（move・total・reason・features）を入れる",
#     "next_position（まるの内部の局面）は記録に含めない"
#   ],
#   "引数": {
#     "result": "maru_decision.decide の戻り値",
#     "sfen": "決定の入力にした Core の SFEN",
#     "move_usi": "実際に提出して採用された手の USI（採用なしなら None）"
#   },
#   "戻り値": {"record": "JSON 化できる辞書"},
#   "補足": ["stream は maru_raw。relabel 後の派生データとは混ぜない"]
# }
def decision_record(result: dict, sfen: str, move_usi: Optional[str]) -> dict:
    traces = [
        {
            "move": trace["move"],
            "total": trace["total"],
            "reason": trace["reason"],
            "features": trace["features"],
            "order": trace["order"],
        }
        for trace in result["traces"]
    ]
    return {
        "schema": DECISION_SCHEMA,
        "stream": STREAM_RAW,
        "provenance": result["provenance"],
        "sfen": sfen,
        "ply": ply_of_sfen(sfen),
        "stop_reason": result["stop_reason"],
        "decision_status": result["decision_status"],
        "move_usi": move_usi,
        "budget_used": result["budget_used"],
        "fruit_events": result["fruit_events"],
        "proposals": result["proposals"],
        "traces": traces,
    }


# {
#   "責務": {"rejected_records": "Core に拒否された提案を、由来つきの記録の列にする（canonical 棋譜には入れない）"},
#   "処理": ["決定結果の提案のうち accepted が偽のものを取り出す", "各提案に局面・版・seed・retry_index を付ける"],
#   "引数": {
#     "result": "maru_decision.decide の戻り値",
#     "sfen": "提案の入力にした Core の SFEN",
#     "move_usi_of": "まるの手の key を USI へ変換する関数"
#   },
#   "戻り値": {"records": "拒否記録の辞書の配列"}
# }
def rejected_records(result: dict, sfen: str, move_usi_of) -> list[dict]:
    records = []
    for proposal in result["proposals"]:
        if proposal["accepted"]:
            continue
        records.append(
            {
                "schema": REJECTED_SCHEMA,
                "stream": STREAM_RAW,
                "provenance": result["provenance"],
                "sfen": sfen,
                "ply": ply_of_sfen(sfen),
                "proposed_usi": move_usi_of(proposal["move"]),
                "accepted": False,
                "category": proposal["category"],
                "retry_index": proposal["retry_index"],
            }
        )
    return records
