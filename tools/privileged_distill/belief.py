"""Imperfect-information belief-compatible target: 公開情報に整合する隠れ状態だけで教師の判断を平均する（Issue #316）。

完全情報の教師が「相手の牌を知っているから」と出した target をそのまま蒸留すると、生徒の観測では
再現できない。ここでは公開観測と整合する隠れ状態をサンプルし、尤度で重み付けして平均します。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Callable, Dict, Sequence

import numpy as np

from .native import mix_policies
from .teacher import RichTarget


# {
#   "責務": {"BeliefTarget": "公開観測に整合した信念 target（方策・価値・有効標本数）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "soft_policy": "尤度で重み付けした方策の平均（和 1）",
#     "value": "尤度で重み付けした価値の平均",
#     "consistent_count": "公開観測と整合した隠れ状態の数",
#     "effective_sample_size": "有効標本数（重みの偏りの指標）"
#   }
# }
@dataclass(frozen=True)
class BeliefTarget:
    soft_policy: np.ndarray
    value: float
    consistent_count: int
    effective_sample_size: float


# {
#   "責務": {"belief_target": "隠れ状態のサンプルを公開観測の尤度で重み付けし、教師の判断を平均する"},
#   "処理": [
#     "各隠れ状態について、公開観測と合わせた完全状態を教師に評価させる",
#     "尤度が 0 の隠れ状態（整合しない）は捨てる",
#     "残りを尤度で重み付けして方策と価値を平均する"
#   ],
#   "引数": {
#     "public_obs": "公開観測",
#     "hidden_states": "公開観測と独立に引いた隠れ状態の列",
#     "teacher_fn": "完全状態（公開観測と隠れ状態の組）を受けて RichTarget を返す関数",
#     "likelihood_fn": "公開観測と隠れ状態の尤度（0 以上）"
#   },
#   "戻り値": {"target": "BeliefTarget"},
#   "エラー": {"ValueError": "整合する隠れ状態が 1 つも無い"}
# }
def belief_target(
    public_obs: Any,
    hidden_states: Sequence[Any],
    teacher_fn: Callable[[Any, Any], RichTarget],
    likelihood_fn: Callable[[Any, Any], float],
) -> BeliefTarget:
    policies = []
    values = []
    weights = []
    for hidden in hidden_states:
        w = float(likelihood_fn(public_obs, hidden))
        if w < 0:
            raise ValueError("尤度は 0 以上です")
        if w == 0.0:
            continue
        target = teacher_fn(public_obs, hidden)
        policies.append(target.soft_policy)
        values.append(target.value)
        weights.append(w)
    if not weights:
        raise ValueError("公開観測と整合する隠れ状態がありません")
    w = np.asarray(weights, dtype=np.float64)
    total = w.sum()
    policy = mix_policies(w, [p.reshape(1, -1) for p in policies])[0].astype(np.float64)
    value = float(np.dot(w, np.asarray(values)) / total)
    ess = float(total**2 / np.dot(w, w))
    return BeliefTarget(soft_policy=policy / policy.sum(), value=value, consistent_count=len(weights), effective_sample_size=ess)


# {
#   "責務": {"perfect_information_target": "真の隠れ状態 1 つだけで作る教師 target（比較用・蒸留に使ってはいけない）"},
#   "処理": ["真の隠れ状態で教師を 1 回評価し、その方策と価値を返す"],
#   "引数": {"public_obs": "公開観測", "true_hidden": "真の隠れ状態", "teacher_fn": "教師関数"},
#   "戻り値": {"policy": "方策", "value": "価値"}
# }
def perfect_information_target(public_obs: Any, true_hidden: Any, teacher_fn: Callable[[Any, Any], RichTarget]) -> Dict[str, Any]:
    target = teacher_fn(public_obs, true_hidden)
    return {"policy": target.soft_policy, "value": target.value}


__all__ = ["BeliefTarget", "belief_target", "perfect_information_target"]
