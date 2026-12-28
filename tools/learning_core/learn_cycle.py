"""学習の1サイクル（対局→データ→学習→比較→採用か差し戻し→記録）の順序・契機・採用判定。

学習本体の重い処理は含まない。ここでは順序の検査、契機の判定、採用の判定、記録の組み立てだけを行う。
"""

from __future__ import annotations

from typing import Any, Dict, Iterable, List, Mapping, Optional

# 学習サイクルの段階。この順に進める（Issue #428）。
CYCLE_STEPS = ("games", "dataset", "train", "compare", "decide", "record")

TRIGGER_GAME_END = "game_end"
TRIGGER_EVERY_N = "every_n"
TRIGGER_REALTIME = "realtime"
TRIGGERS = (TRIGGER_GAME_END, TRIGGER_EVERY_N, TRIGGER_REALTIME)


# {
#   "責務": {"next_step": "完了済みの段階から、次に進むべき段階を返す"},
#   "処理": ["done が CYCLE_STEPS の先頭からの連続した並びか検査する", "残りが無ければ None を返す", "残りの先頭を返す"],
#   "引数": {"done": "完了済みの段階名の並び（CYCLE_STEPS の接頭辞であること）"},
#   "戻り値": {"step": "次の段階名。全段階が完了済みなら None"},
#   "エラー": {"ValueError": "done が段階の順序に反するとき（飛ばし、重複、未知の段階を含む）"}
# }
def next_step(done: Iterable[str]) -> Optional[str]:
    done_list: List[str] = list(done)
    expected = CYCLE_STEPS[: len(done_list)]
    if tuple(done_list) != expected:
        raise ValueError(f"学習サイクルの段階順序が不正です: {done_list!r}")
    if len(done_list) == len(CYCLE_STEPS):
        return None
    return CYCLE_STEPS[len(done_list)]


# {
#   "責務": {"should_trigger": "学習を開始する契機かどうかを判定する"},
#   "処理": [
#     "trigger が終局ごとなら、終局イベントのときだけ真",
#     "trigger が N 局ごとなら、前回からの局数が every_n 以上のとき真（every_n は必須。既定値は置かない）",
#     "trigger がリアルタイムなら、本関数では偽（後続の単位で扱う）"
#   ],
#   "引数": {
#     "trigger": "契機の名前（TRIGGERS のいずれか）",
#     "event": "今回のイベント（終局なら TRIGGER_GAME_END）",
#     "games_since_last": "前回の学習からの局数",
#     "every_n": "N 局ごとの局数（1 以上）。trigger が N 局ごとのときだけ使い、それ以外では無視する。既定値は無い（設計書の仕様不足 #428 を参照）"
#   },
#   "戻り値": {"due": "学習を開始すべきなら真"},
#   "エラー": {"ValueError": "trigger が未知、N 局ごとで every_n が無いか 1 未満のとき"}
# }
def should_trigger(
    trigger: str,
    event: str,
    games_since_last: int,
    every_n: Optional[int] = None,
) -> bool:
    if trigger not in TRIGGERS:
        raise ValueError(f"未知の契機です: {trigger!r}")
    if trigger == TRIGGER_EVERY_N:
        if every_n is None:
            raise ValueError("N 局ごとの契機には every_n の指定が必要です")
        if every_n < 1:
            raise ValueError(f"N 局ごとの局数は 1 以上である必要があります: {every_n!r}")
    if trigger == TRIGGER_GAME_END:
        return event == TRIGGER_GAME_END
    if trigger == TRIGGER_EVERY_N:
        return games_since_last >= every_n
    return False


# {
#   "責務": {"decide_adoption": "学習前後の目的指標と安全指標から、更新を採用するか差し戻すかを決める"},
#   "処理": [
#     "before と after に target と guards の全指標があるか検査する",
#     "目的指標が学習前より大きいかを調べる（大きさは高いほど良い）",
#     "各安全指標が学習前から許容量以上に下がっていないかを調べる",
#     "両方満たすときだけ採用する。それ以外は差し戻す"
#   ],
#   "引数": {
#     "before": "学習前の指標（名前から値への辞書、高いほど良い）",
#     "after": "学習後の指標（同じ名前の辞書）",
#     "target": "設計書で決めた目的指標の名前",
#     "guards": "安全指標の名前から許容する低下量への辞書（0 なら低下不可）"
#   },
#   "戻り値": {"decision": "adopt（採用）または revert（差し戻し）と、理由 reason を持つ辞書"},
#   "エラー": {"ValueError": "必要な指標が欠けている、または許容量が負のとき"}
# }
def decide_adoption(
    before: Mapping[str, float],
    after: Mapping[str, float],
    target: str,
    guards: Mapping[str, float],
) -> Dict[str, Any]:
    for name, tolerance in guards.items():
        if tolerance < 0:
            raise ValueError(f"安全指標の許容量は負にできません: {name!r}")
    required = [target, *guards.keys()]
    for name in required:
        if name not in before or name not in after:
            raise ValueError(f"学習前後の両方に指標が必要です: {name!r}")
    if not after[target] > before[target]:
        return {"decision": "revert", "reason": f"目的指標 {target} が改善していません"}
    for name, tolerance in guards.items():
        if after[name] < before[name] - tolerance:
            return {
                "decision": "revert",
                "reason": f"安全指標 {name} が許容量を超えて下がりました",
            }
    return {
        "decision": "adopt",
        "reason": f"目的指標 {target} が改善し、安全指標は許容内です",
    }


# {
#   "責務": {"build_cycle_record": "1 サイクルの結果を、再現に必要な情報をそろえた記録の辞書にする"},
#   "処理": ["データセット ID・学習前後のチェックポイント・指標・判定を辞書にまとめる", "判定が無い（未実施の段階がある）場合は ValueError にする"],
#   "引数": {
#     "dataset_id": "学習に使ったデータセットの ID",
#     "checkpoint_before": "学習前のチェックポイントの ID",
#     "checkpoint_after": "学習後のチェックポイントの ID",
#     "before": "学習前の指標",
#     "after": "学習後の指標",
#     "decision": "decide_adoption の戻り値",
#     "trigger": "契機の名前"
#   },
#   "戻り値": {"record": "サイクルの記録（JSON 化できる辞書）"},
#   "エラー": {"ValueError": "decision に decision か reason が無いとき"}
# }
def build_cycle_record(
    dataset_id: str,
    checkpoint_before: str,
    checkpoint_after: str,
    before: Mapping[str, float],
    after: Mapping[str, float],
    decision: Mapping[str, Any],
    trigger: str,
) -> Dict[str, Any]:
    if "decision" not in decision or "reason" not in decision:
        raise ValueError("判定には decision と reason が必要です")
    return {
        "steps": list(CYCLE_STEPS),
        "trigger": trigger,
        "dataset_id": dataset_id,
        "checkpoint_before": checkpoint_before,
        "checkpoint_after": checkpoint_after,
        "metrics_before": dict(before),
        "metrics_after": dict(after),
        "decision": decision["decision"],
        "reason": decision["reason"],
    }
