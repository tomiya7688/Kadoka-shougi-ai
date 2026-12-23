#!/usr/bin/env python3
"""忘れかけた局面を再学習へ戻すための純粋な規則。学習の実行と局面の収集は行わない。"""

from __future__ import annotations

import math
from typing import Sequence

# 経過の時間要素が 1 に届く学習サイクル数。Issue #271 で決めた既定値で、実データを見て調整する。
ELAPSED_FULL_CYCLES = 10
# 局面 1 件に必要な項目名。
POSITION_KEYS = ("position_id", "cycles_since_trained", "best_accuracy", "current_accuracy")


# {
#   "責務": {"ReplayError": "忘却度の計算と選択に使う入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ReplayError": "局面の項目・正答率・件数・再生割合の値が不正なとき送出される"}
# }
class ReplayError(ValueError):
    pass


# {
#   "責務": {"check_count": "件数や経過の値が 0 以上の整数か検査する"},
#   "処理": ["bool でない int か検査する", "0 以上か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った整数"},
#   "エラー": {"ReplayError": "整数でない、bool、または負の値のとき"}
# }
def check_count(name: str, value: object) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise ReplayError(f"{name} は整数で指定してください: {value!r}")
    if value < 0:
        raise ReplayError(f"{name} は 0 以上で指定してください: {value}")
    return value


# {
#   "責務": {"check_unit": "正答率や割合が 0 以上 1 以下の有限な数か検査する"},
#   "処理": ["bool でない数値か検査する", "有限な値か検査する", "0 以上 1 以下か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った値（float）"},
#   "エラー": {"ReplayError": "数値でない、bool、有限でない、または範囲外のとき"}
# }
def check_unit(name: str, value: object) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ReplayError(f"{name} は数値で指定してください: {value!r}")
    number = float(value)
    if not math.isfinite(number):
        raise ReplayError(f"{name} は有限な数で指定してください: {value!r}")
    if not 0.0 <= number <= 1.0:
        raise ReplayError(f"{name} は 0 以上 1 以下で指定してください: {number}")
    return number


# {
#   "責務": {"forgetting_score": "局面の忘却度を、正答率の低下量と最終学習からの経過から計算する"},
#   "処理": [
#     "過去最高と現在の正答率から低下量を求め、負なら 0 にする",
#     "経過を ELAPSED_FULL_CYCLES で割り、1 を上限にした時間要素を求める",
#     "低下量に時間要素を掛けて忘却度とする"
#   ],
#   "引数": {
#     "cycles_since_trained": "最終学習から経過した学習サイクル数（0 以上の整数）",
#     "best_accuracy": "過去最高の正答率（0 以上 1 以下）",
#     "current_accuracy": "現在の正答率（0 以上 1 以下）"
#   },
#   "戻り値": {"score": "忘却度（0 以上 1 以下の float）"},
#   "副作用": {},
#   "エラー": {"ReplayError": "経過が整数でない・負、または正答率が範囲外のとき"},
#   "補足": [
#     "学習直後（経過 0）の局面は忘却度 0 になり、まだ忘れていないものとして扱う",
#     "過去最高より現在が高い局面（低下なし）も 0 になる",
#     "低下量だけでは、最初から正答できなかった局面（hard example）は選ばれない"
#   ]
# }
def forgetting_score(
    cycles_since_trained: int, best_accuracy: float, current_accuracy: float
) -> float:
    elapsed = check_count("cycles_since_trained", cycles_since_trained)
    best = check_unit("best_accuracy", best_accuracy)
    current = check_unit("current_accuracy", current_accuracy)
    drop = max(0.0, best - current)
    time_factor = min(1.0, elapsed / ELAPSED_FULL_CYCLES)
    return drop * time_factor


# {
#   "責務": {"check_position": "局面 1 件の項目を検査し、忘却度を付けて返す"},
#   "処理": ["必要な項目が揃っているか検査する", "position_id が空でない文字列か検査する", "忘却度を計算する"],
#   "引数": {"position": "position_id・cycles_since_trained・best_accuracy・current_accuracy を持つ辞書"},
#   "戻り値": {"entry": "position_id と forgetting（忘却度）を持つ辞書"},
#   "エラー": {"ReplayError": "項目が欠落、position_id が不正、または値が不正なとき"}
# }
def check_position(position: object) -> dict:
    if not isinstance(position, dict):
        raise ReplayError(f"局面はオブジェクトで指定してください: {position!r}")
    for key in POSITION_KEYS:
        if key not in position:
            raise ReplayError(f"局面に {key} がありません: {position!r}")
    position_id = position["position_id"]
    if not isinstance(position_id, str) or not position_id:
        raise ReplayError(f"position_id は空でない文字列で指定してください: {position_id!r}")
    score = forgetting_score(
        position["cycles_since_trained"],
        position["best_accuracy"],
        position["current_accuracy"],
    )
    return {"position_id": position_id, "forgetting": score}


# {
#   "責務": {"select_forgetting_positions": "忘却度が閾値以上の局面を、忘却度の高い順に上限件数まで選ぶ"},
#   "処理": [
#     "上限件数と閾値を検査する",
#     "各局面を検査して忘却度を付ける",
#     "position_id の重複を拒否する",
#     "忘却度が 0 より大きく閾値以上の局面だけを残す",
#     "忘却度の高い順（同点は position_id の昇順）に並べ、上限件数まで取る"
#   ],
#   "引数": {
#     "positions": "局面の辞書の並び（position_id・cycles_since_trained・best_accuracy・current_accuracy）",
#     "max_count": "選ぶ件数の上限（0 以上の整数。0 なら何も選ばない）",
#     "min_forgetting": "選ぶ最低の忘却度（0 以上 1 以下）。0 でも忘却度 0 の局面は選ばない"
#   },
#   "戻り値": {"selected": "position_id と forgetting を持つ辞書の並び（忘却度の高い順）"},
#   "副作用": {},
#   "エラー": {"ReplayError": "上限件数・閾値が不正、局面が不正、または position_id が重複するとき"},
#   "補足": ["上限件数の既定値は置かない。呼び出し側が必ず指定する"]
# }
def select_forgetting_positions(
    positions: Sequence[dict], max_count: int, min_forgetting: float
) -> list[dict]:
    limit = check_count("max_count", max_count)
    threshold = check_unit("min_forgetting", min_forgetting)
    entries = [check_position(p) for p in positions]
    seen: set[str] = set()
    for entry in entries:
        if entry["position_id"] in seen:
            raise ReplayError(f"position_id が重複しています: {entry['position_id']}")
        seen.add(entry["position_id"])
    forgotten = [e for e in entries if e["forgetting"] > 0.0 and e["forgetting"] >= threshold]
    forgotten.sort(key=lambda e: (-e["forgetting"], e["position_id"]))
    return forgotten[:limit]


# {
#   "責務": {"replay_share": "忘れかけた局面の件数と通常の件数から、再生割合を計算する"},
#   "処理": [
#     "件数と上限割合を検査する",
#     "両方が 0 なら例外にする",
#     "再生件数を両件数の合計で割って割合を出す",
#     "上限割合を超えないように切り詰める"
#   ],
#   "引数": {
#     "replay_count": "選んだ忘れかけた局面の件数（0 以上の整数）",
#     "regular_count": "通常の局面の件数（0 以上の整数）",
#     "max_share": "再生割合の上限（0 以上 1 以下）"
#   },
#   "戻り値": {"share": "再生割合（0 以上 max_share 以下の float）"},
#   "副作用": {},
#   "エラー": {"ReplayError": "件数や上限が不正、または両方の件数が 0 のとき"},
#   "補足": [
#     "戻り値は curriculum の light_replay_ratio と同じ 0 以上 1 以下の割合として扱える",
#     "上限割合は、通常の局面を再生で埋もれさせないための制限"
#   ]
# }
def replay_share(replay_count: int, regular_count: int, max_share: float) -> float:
    replay = check_count("replay_count", replay_count)
    regular = check_count("regular_count", regular_count)
    cap = check_unit("max_share", max_share)
    if replay + regular == 0:
        raise ReplayError("再生する局面も通常の局面もありません（件数が両方 0）")
    share = replay / (replay + regular)
    return min(share, cap)
