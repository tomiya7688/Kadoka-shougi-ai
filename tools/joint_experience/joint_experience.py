#!/usr/bin/env python3
"""Joint Experience Best Response（#238）の純粋部分。共通対局データの共有計画と、3方式の重み計算だけを行う。学習・対局評価は行わない。"""

from __future__ import annotations

import math
import random

# 比較する重みの方式。これ以外の method はエラーにする（既定値は作らない）。
METHODS = ("conservative", "exploration_augmented", "hybrid")
# 重みの上限。収集時より行動確率が高い行動の重みを、この値で頭打ちにする。#238 既定値は 1.0（上限を超える重みを作らない安全側）。
RATIO_CLIP_UPPER = 1.0  # #238
# 探索拡張の重みの下限。収集時にほぼ出なかった行動も、この重みを最低限持つ。#238 既定値は 0.1（既存の類似実装が無いため桁を揃えた値）。
EXPLORATION_FLOOR = 0.1  # #238
# hybrid で conservative 側に掛ける比率。残りは exploration_augmented 側に掛ける。#238 既定値は 0.5（両方式を等しく混ぜる）。
HYBRID_ALPHA = 0.5  # #238


# {
#   "責務": {"JointExperienceError": "共有計画と重み計算に使う入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"JointExperienceError": "軌跡・学習者・件数・方式・確率の値が不正なとき送出される"}
# }
class JointExperienceError(ValueError):
    pass


# {
#   "責務": {"check_count": "件数や長さの値が 1 以上の整数か検査する"},
#   "処理": ["bool でない int か検査する", "1 以上か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った整数"},
#   "エラー": {"JointExperienceError": "整数でない、bool、または 1 未満のとき"}
# }
def check_count(name: str, value: object) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise JointExperienceError(f"{name} は整数で指定してください: {value!r}")
    if value < 1:
        raise JointExperienceError(f"{name} は 1 以上で指定してください: {value}")
    return value


# {
#   "責務": {"check_probability": "確率の値が (lower, 1] または [0, 1] の有限な実数か検査する"},
#   "処理": ["bool でない実数か検査する", "有限か検査する", "範囲を検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値", "allow_zero": "0 を許すなら True"},
#   "戻り値": {"value": "検査を通った値を float にしたもの"},
#   "エラー": {"JointExperienceError": "実数でない、非有限、または範囲外のとき"}
# }
def check_probability(name: str, value: object, allow_zero: bool) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise JointExperienceError(f"{name} は実数で指定してください: {value!r}")
    number = float(value)
    if not math.isfinite(number):
        raise JointExperienceError(f"{name} は有限な値で指定してください: {value!r}")
    lower_ok = number >= 0.0 if allow_zero else number > 0.0
    if not lower_ok or number > 1.0:
        bound = "0 以上" if allow_zero else "0 より大きい"
        raise JointExperienceError(f"{name} は {bound} 1 以下で指定してください: {value!r}")
    return number


# {
#   "責務": {"check_trajectories": "共通対局データの軌跡を検査し、ID の一覧を返す"},
#   "処理": ["軌跡が空でないか検査する", "各軌跡の id が空でない文字列で一意か検査する", "steps が空でないか検査する", "各 step の action が空でない文字列か検査する", "behavior_prob が (0, 1] か検査する", "return が有限な実数か検査する"],
#   "引数": {"trajectories": "id・steps・return を持つ軌跡の配列。steps は action と behavior_prob を持つ辞書の配列"},
#   "戻り値": {"ids": "検査を通った軌跡 ID の配列（入力順）"},
#   "エラー": {"JointExperienceError": "軌跡が空、ID が重複・不正、steps が不正、確率や return が不正なとき"}
# }
def check_trajectories(trajectories: list[dict]) -> list[str]:
    if not trajectories:
        raise JointExperienceError("軌跡は 1 件以上必要です")
    ids: list[str] = []
    seen: set[str] = set()
    for trajectory in trajectories:
        traj_id = trajectory.get("id") if isinstance(trajectory, dict) else None
        if not isinstance(traj_id, str) or not traj_id:
            raise JointExperienceError(f"軌跡の id は空でない文字列で指定してください: {traj_id!r}")
        if traj_id in seen:
            raise JointExperienceError(f"軌跡の id が重複しています: {traj_id}")
        seen.add(traj_id)
        steps = trajectory.get("steps")
        if not isinstance(steps, list) or not steps:
            raise JointExperienceError(f"軌跡 {traj_id} の steps は 1 件以上必要です")
        for step in steps:
            action = step.get("action") if isinstance(step, dict) else None
            if not isinstance(action, str) or not action:
                raise JointExperienceError(f"軌跡 {traj_id} の action は空でない文字列で指定してください")
            check_probability(f"軌跡 {traj_id} の behavior_prob", step.get("behavior_prob"), allow_zero=False)
        ret = trajectory.get("return")
        if isinstance(ret, bool) or not isinstance(ret, (int, float)) or not math.isfinite(float(ret)):
            raise JointExperienceError(f"軌跡 {traj_id} の return は有限な実数で指定してください: {ret!r}")
        ids.append(traj_id)
    return ids


# {
#   "責務": {"check_learners": "response 学習者の名前が空でなく一意か検査する"},
#   "処理": ["一覧が空でないか検査する", "各名前が空でない文字列か検査する", "名前が重複しないか検査する"],
#   "引数": {"learner_names": "Main / Exploiters / Specialists などの学習者名の配列"},
#   "戻り値": {"names": "検査を通った学習者名の配列（入力順）"},
#   "エラー": {"JointExperienceError": "一覧が空、名前が空・非文字列、または重複しているとき"}
# }
def check_learners(learner_names: list[str]) -> list[str]:
    if not learner_names:
        raise JointExperienceError("学習者は 1 件以上必要です")
    seen: set[str] = set()
    for name in learner_names:
        if not isinstance(name, str) or not name:
            raise JointExperienceError(f"学習者名は空でない文字列で指定してください: {name!r}")
        if name in seen:
            raise JointExperienceError(f"学習者名が重複しています: {name}")
        seen.add(name)
    return list(learner_names)


# {
#   "責務": {"plan_shared_reuse": "同じ軌跡プールを複数の学習者へ共有する計画を、学習者ごとの抽選結果として作る"},
#   "処理": ["軌跡 ID と学習者名を検査する", "件数が軌跡数以下か検査する", "学習者名と seed から学習者ごとの乱数列を作る", "各学習者が軌跡プールから重複なしで per_learner 件を抽選する", "軌跡ごとに何人の学習者が使うかを数える"],
#   "引数": {"trajectory_ids": "共通対局データの軌跡 ID の配列", "learner_names": "学習者名の配列", "per_learner": "1 人の学習者が使う軌跡数（1 以上、軌跡数以下）", "seed": "再現用の乱数初期値（文字列）"},
#   "戻り値": {"plan": "learners（学習者名から抽選された ID の配列への辞書）と usage（ID から使う学習者数への辞書）を持つ辞書"},
#   "副作用": {},
#   "エラー": {"JointExperienceError": "ID・学習者名が不正、件数が不正、または per_learner が軌跡数を超えるとき"}
# }
def plan_shared_reuse(
    trajectory_ids: list[str],
    learner_names: list[str],
    per_learner: int,
    seed: str,
) -> dict:
    if not trajectory_ids:
        raise JointExperienceError("軌跡 ID は 1 件以上必要です")
    names = check_learners(learner_names)
    count = check_count("per_learner", per_learner)
    if count > len(trajectory_ids):
        raise JointExperienceError(
            f"per_learner は軌跡数以下で指定してください: {count} > {len(trajectory_ids)}"
        )
    if not isinstance(seed, str):
        raise JointExperienceError(f"seed は文字列で指定してください: {seed!r}")
    learners: dict[str, list[str]] = {}
    usage: dict[str, int] = {traj_id: 0 for traj_id in trajectory_ids}
    for name in names:
        # 学習者名ごとに乱数列を分けるため、同じ seed でも学習者の抽選結果は互いに独立になる。
        rng = random.Random(f"{seed}:{name}")
        picked = rng.sample(list(trajectory_ids), count)
        learners[name] = picked
        for traj_id in picked:
            usage[traj_id] += 1
    return {"learners": learners, "usage": usage}


# {
#   "責務": {"importance_ratio": "学習中の行動確率と収集時の行動確率の比（重要度比）を返す"},
#   "処理": ["学習中の確率を 0 以上 1 以下で検査する", "収集時の確率を 0 より大きく 1 以下で検査する", "比を計算する"],
#   "引数": {"target_prob": "学習中の方策がその行動を選ぶ確率", "behavior_prob": "収集時に対局でその行動が選ばれた確率"},
#   "戻り値": {"ratio": "target_prob / behavior_prob"},
#   "エラー": {"JointExperienceError": "確率が範囲外、非有限、または実数でないとき"}
# }
def importance_ratio(target_prob: object, behavior_prob: object) -> float:
    target = check_probability("target_prob", target_prob, allow_zero=True)
    behavior = check_probability("behavior_prob", behavior_prob, allow_zero=False)
    return target / behavior


# {
#   "責務": {"method_weight": "1 step の学習重みを、指定された方式で計算する"},
#   "処理": ["method が既知か検査する", "重要度比を求める", "RATIO_CLIP_UPPER で頭打ちにした値を作る", "方式ごとに conservative・exploration_augmented・hybrid の式で重みを作る"],
#   "引数": {"method": "conservative、exploration_augmented、hybrid のいずれか", "target_prob": "学習中の方策の行動確率", "behavior_prob": "収集時の行動確率"},
#   "戻り値": {"weight": "0 以上の重み。conservative は頭打ち値、exploration_augmented は頭打ち値と下限の大きい方、hybrid は両者を HYBRID_ALPHA で混ぜた値"},
#   "副作用": {},
#   "エラー": {"JointExperienceError": "method が未知、または確率が不正なとき"}
# }
def method_weight(method: str, target_prob: object, behavior_prob: object) -> float:
    if method not in METHODS:
        raise JointExperienceError(f"未知の方式です: {method}（使えるのは {', '.join(METHODS)}）")
    clipped = min(importance_ratio(target_prob, behavior_prob), RATIO_CLIP_UPPER)
    if method == "conservative":
        return clipped
    explored = max(clipped, EXPLORATION_FLOOR)
    if method == "exploration_augmented":
        return explored
    return HYBRID_ALPHA * clipped + (1.0 - HYBRID_ALPHA) * explored


# {
#   "責務": {"trajectory_weights": "1 軌跡の全 step について、同じ方式で学習重みを並べる"},
#   "処理": ["軌跡を検査する", "学習中の確率の列と step 数が一致するか検査する", "各 step について method_weight を呼ぶ"],
#   "引数": {"trajectory": "検査済みの軌跡（steps に action と behavior_prob を持つ）", "target_probs": "各 step で学習中の方策が行動を選ぶ確率の配列", "method": "conservative、exploration_augmented、hybrid のいずれか"},
#   "戻り値": {"weights": "step ごとの重みの配列"},
#   "副作用": {},
#   "エラー": {"JointExperienceError": "軌跡が不正、確率の列の長さが step 数と違う、または method が未知のとき"}
# }
def trajectory_weights(trajectory: dict, target_probs: list[float], method: str) -> list[float]:
    check_trajectories([trajectory])
    steps = trajectory["steps"]
    if len(target_probs) != len(steps):
        raise JointExperienceError(
            f"target_probs の件数が step 数と一致しません: {len(target_probs)} != {len(steps)}"
        )
    return [
        method_weight(method, target, step["behavior_prob"])
        for target, step in zip(target_probs, steps)
    ]
