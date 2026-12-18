"""賢者メリースライム Expert I/F: 双方向接続のための専門家アダプタと、ユナの返却形式（Issue #316 / #16）。

方向 1: メリースライムを教師の専門家として使う（MerrySlimeExpert）。
方向 2: ユナを安価な専門家として返す（DeployReply）。返却には provenance と教師との差の見積もりを含める。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Callable, Dict, Mapping, Optional

import numpy as np

from privileged_distill.firewall import StudentOutput
from privileged_distill.teacher import ExpertOutput, RichTarget

# 本番の生徒の不確実性がこの値を超えたら、より強い専門家への委譲を求める（仮の値、#316 実測後に定義）
NEED_STRONGER_EXPERT_UNCERTAINTY = 1.0


# {
#   "責務": {"MerrySlimeExpert": "賢者メリースライムの評価器を教師の Expert I/F に包む"},
#   "処理": ["エンジン関数の出力（方策の辞書・価値・探索ノード数）を ExpertOutput に変換する"],
#   "引数": {"engine": "状態と予算を受け、方策の辞書・価値・ノード数を返す関数", "policy_dim": "方策の次元", "cost_per_node": "1 ノードあたりの計算量"},
#   "戻り値": {},
#   "フィールド": {"name": "専門家の名前（merry_slime）", "policy_dim": "方策の次元"}
# }
class MerrySlimeExpert:
    name = "merry_slime"

    def __init__(self, engine: Callable[[Any, float], Mapping[str, Any]], policy_dim: int, cost_per_node: float = 1e-3, calibration: float = 1.0, historical_strength: float = 1.0) -> None:
        if policy_dim < 1 or cost_per_node < 0:
            raise ValueError("方策の次元と計算量の係数の値が不正です")
        self._engine = engine
        self.policy_dim = policy_dim
        self.cost_per_node = cost_per_node
        self.calibration = calibration
        self.historical_strength = historical_strength

    # {
    #   "責務": {"evaluate": "メリースライムで状態を評価し、ExpertOutput を返す"},
    #   "処理": [
    #     "エンジンを予算付きで呼ぶ",
    #     "方策の辞書を次元付きの密なベクトルにし、和 1 に正規化する",
    #     "ノード数から計算量を求める"
    #   ],
    #   "引数": {"state": "特権状態", "budget": "残り予算"},
    #   "戻り値": {"output": "ExpertOutput"},
    #   "エラー": {"ValueError": "方策が空、または添字が範囲外"}
    # }
    def evaluate(self, state: Any, budget: float) -> ExpertOutput:
        raw = self._engine(state, budget)
        policy = np.zeros(self.policy_dim, dtype=np.float64)
        for index, prob in dict(raw["policy"]).items():
            index = int(index)
            if not 0 <= index < self.policy_dim:
                raise ValueError("方策の添字が範囲外です")
            policy[index] += float(prob)
        if policy.sum() <= 0:
            raise ValueError("方策が空です")
        policy = policy / policy.sum()
        cost = float(raw["nodes"]) * self.cost_per_node
        return ExpertOutput(
            name=self.name,
            policy=policy,
            value=float(np.clip(raw["value"], -1.0, 1.0)),
            cost=cost,
            historical_strength=self.historical_strength,
            calibration=self.calibration,
        )


# {
#   "責務": {"DeployReply": "ユナがメリースライムへ返す判断（方策・価値・信頼・出所・教師との差・委譲要否）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "policy": "方策", "value": "価値", "student_confidence": "生徒の信頼度（0 から 1）",
#     "provenance": "蒸留元の教師の出所", "teacher_student_gap": "教師の価値との差の見積もり",
#     "need_stronger_expert": "より強い専門家への委譲が必要か"
#   }
# }
@dataclass(frozen=True)
class DeployReply:
    policy: np.ndarray
    value: float
    student_confidence: float
    provenance: str
    teacher_student_gap: float
    need_stronger_expert: bool


# {
#   "責務": {"make_reply": "生徒の出力と（分かれば）教師 target から返却形式を作る"},
#   "処理": [
#     "信頼度を 1 から不確実性を引いて 0 から 1 に収める",
#     "教師があれば価値の差と方策の全変動距離の和を差の見積もりにする",
#     "不確実性が閾値を超えたら委譲を求める"
#   ],
#   "引数": {"student": "生徒の出力", "teacher": "教師の RichTarget（省略可）", "provenance": "蒸留元の出所"},
#   "戻り値": {"reply": "DeployReply"}
# }
def make_reply(student: StudentOutput, teacher: Optional[RichTarget], provenance: str) -> DeployReply:
    confidence = float(min(1.0, max(0.0, 1.0 - student.uncertainty)))
    gap = 0.0
    if teacher is not None:
        gap = abs(student.value - teacher.value) + 0.5 * float(np.abs(student.policy - teacher.soft_policy).sum())
    return DeployReply(
        policy=student.policy,
        value=student.value,
        student_confidence=confidence,
        provenance=provenance,
        teacher_student_gap=float(gap),
        need_stronger_expert=bool(student.uncertainty > NEED_STRONGER_EXPERT_UNCERTAINTY),
    )


__all__ = ["NEED_STRONGER_EXPERT_UNCERTAINTY", "MerrySlimeExpert", "DeployReply", "make_reply"]
