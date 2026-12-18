"""Privileged Teacher: 計算・専門家・再解析の特権から、リッチな判断 target を作る（Issue #316）。

教師は学習時だけ動きます。出力は RichTarget（soft policy・value・WDL・regret・信頼度・不一致）で、
生の特権情報はそのまま渡しません。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Dict, List, Optional, Protocol, Sequence, Tuple

import numpy as np


class BudgetExceeded(RuntimeError):
    # {
    #   "責務": {"BudgetExceeded": "教師の計算予算を超えた要求を表す例外"},
    #   "処理": ["RuntimeError を継承する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"BudgetExceeded": "残り予算より大きい消費要求"}
    # }
    pass


# {
#   "責務": {"ExpertOutput": "1 人の専門家（探索器・評価器）の出力"},
#   "処理": ["方策・価値・計算量・信頼に関する重みを保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "name": "専門家の名前",
#     "policy": "方策の確率（長さ policy_dim、和 1）",
#     "value": "価値（-1 から 1）",
#     "cost": "計算量（予算の単位）",
#     "historical_strength": "過去の強さの重み（0 から 1）",
#     "calibration": "確率の較正の重み（0 から 1）"
#   }
# }
@dataclass(frozen=True)
class ExpertOutput:
    name: str
    policy: np.ndarray
    value: float
    cost: float
    historical_strength: float = 1.0
    calibration: float = 1.0

    # {
    #   "責務": {"__post_init__": "出力の値域と型を検査する"},
    #   "処理": ["方策の和・非負・value の範囲・cost の非負を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "値域外の値がある"}
    # }
    def __post_init__(self) -> None:
        p = np.asarray(self.policy, dtype=np.float64)
        if p.ndim != 1 or p.size == 0 or np.any(p < 0) or not np.isclose(p.sum(), 1.0, atol=1e-6):
            raise ValueError(f"方策は非負で和 1 の 1 次元配列です: {self.name}")
        if not -1.0 <= self.value <= 1.0:
            raise ValueError(f"価値は -1 から 1 です: {self.name}")
        if self.cost < 0 or not 0.0 <= self.historical_strength <= 1.0 or not 0.0 <= self.calibration <= 1.0:
            raise ValueError(f"計算量と重みの値域が不正です: {self.name}")


# {
#   "責務": {"Expert": "教師の専門家が満たす I/F（探索器・評価器・外部エンジンの包み）"},
#   "処理": ["name と evaluate を持つ"],
#   "引数": {},
#   "戻り値": {},
#   "補足": {"evaluate": "状態と予算を受け、ExpertOutput を返す"}
# }
class Expert(Protocol):
    name: str

    # {
    #   "責務": {"evaluate": "特権状態を評価する"},
    #   "処理": ["状態と残り予算から判断を返す"],
    #   "引数": {"state": "特権状態（教師だけが見る）", "budget": "残り予算"},
    #   "戻り値": {"output": "専門家の出力"}
    # }
    def evaluate(self, state: Any, budget: float) -> ExpertOutput: ...


# {
#   "責務": {"ComputeLedger": "教師の計算量を専門家ごとに記録し、上限を守る"},
#   "処理": ["consume で消費を積み、上限超過を拒否する"],
#   "引数": {"units": "予算の上限（単位）"},
#   "戻り値": {},
#   "フィールド": {"units": "上限", "spent": "消費の合計", "by_expert": "専門家名ごとの消費"}
# }
class ComputeLedger:
    def __init__(self, units: float) -> None:
        if units < 0:
            raise ValueError("予算は 0 以上です")
        self.units = float(units)
        self.spent = 0.0
        self.by_expert: Dict[str, float] = {}

    # {
    #   "責務": {"remaining": "残りの予算を返す"},
    #   "処理": ["上限から消費を引く"],
    #   "引数": {},
    #   "戻り値": {"remaining": "残り単位"}
    # }
    def remaining(self) -> float:
        return self.units - self.spent

    # {
    #   "責務": {"consume": "専門家の計算量を記録する"},
    #   "処理": ["残りを超えるなら拒否し、超えなければ積む"],
    #   "引数": {"name": "専門家名", "cost": "計算量"},
    #   "戻り値": {},
    #   "エラー": {"BudgetExceeded": "残り予算を超える"}
    # }
    def consume(self, name: str, cost: float) -> None:
        if cost > self.remaining() + 1e-12:
            raise BudgetExceeded(f"計算予算を超えます: {name} cost={cost} remaining={self.remaining()}")
        self.spent += cost
        self.by_expert[name] = self.by_expert.get(name, 0.0) + cost


# {
#   "責務": {"RichTarget": "教師の判断を蒸留用 target として表す（生の特権情報は含まない）"},
#   "処理": ["値域を検査する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "soft_policy": "温度付きの方策（和 1）",
#     "value": "統合した価値（-1 から 1）",
#     "wdl": "勝ち・引き分け・負けの確率（和 1）",
#     "regret": "最善手との確率差（0 以上）",
#     "teacher_confidence": "教師の信頼度（0 から 1）",
#     "teacher_disagreement": "専門家間の不一致（0 から 1）",
#     "value_std": "専門家の価値の標準偏差",
#     "best_move": "最善手の添字",
#     "expert_names": "統合に使った専門家の名前",
#     "compute_units": "消費した計算量"
#   }
# }
@dataclass(frozen=True)
class RichTarget:
    soft_policy: np.ndarray
    value: float
    wdl: Tuple[float, float, float]
    regret: np.ndarray
    teacher_confidence: float
    teacher_disagreement: float
    value_std: float
    best_move: int
    expert_names: Tuple[str, ...]
    compute_units: float

    # {
    #   "責務": {"to_record": "JSON に書ける辞書にする"},
    #   "処理": ["配列をリストにし、タプルを列にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_record(self) -> Dict[str, Any]:
        return {
            "soft_policy": self.soft_policy.tolist(),
            "value": self.value,
            "wdl": list(self.wdl),
            "regret": self.regret.tolist(),
            "teacher_confidence": self.teacher_confidence,
            "teacher_disagreement": self.teacher_disagreement,
            "value_std": self.value_std,
            "best_move": self.best_move,
            "expert_names": list(self.expert_names),
            "compute_units": self.compute_units,
        }

    # {
    #   "責務": {"from_record": "to_record の辞書から RichTarget を戻す"},
    #   "処理": ["列を配列に戻す"],
    #   "引数": {"record": "辞書"},
    #   "戻り値": {"target": "RichTarget"}
    # }
    @classmethod
    def from_record(cls, record: Dict[str, Any]) -> "RichTarget":
        return cls(
            soft_policy=np.asarray(record["soft_policy"], dtype=np.float64),
            value=float(record["value"]),
            wdl=tuple(float(x) for x in record["wdl"]),
            regret=np.asarray(record["regret"], dtype=np.float64),
            teacher_confidence=float(record["teacher_confidence"]),
            teacher_disagreement=float(record["teacher_disagreement"]),
            value_std=float(record["value_std"]),
            best_move=int(record["best_move"]),
            expert_names=tuple(record["expert_names"]),
            compute_units=float(record["compute_units"]),
        )


# {
#   "責務": {"soften": "方策を温度付きに変える（温度が高いほど平ら）"},
#   "処理": ["p^(1/T) を正規化する"],
#   "引数": {"policy": "方策", "temperature": "温度（正の値）"},
#   "戻り値": {"soft": "和 1 の方策"},
#   "エラー": {"ValueError": "温度が正でない"}
# }
def soften(policy: np.ndarray, temperature: float) -> np.ndarray:
    if temperature <= 0:
        raise ValueError("温度は正の値です")
    p = np.clip(np.asarray(policy, dtype=np.float64), 1e-12, None) ** (1.0 / temperature)
    return p / p.sum()


# {
#   "責務": {"pairwise_disagreement": "専門家の方策間の平均全変動距離を返す（0 から 1）"},
#   "処理": ["全組合せの全変動距離（半分の L1）を平均する", "専門家が 1 人なら 0"],
#   "引数": {"policies": "方策の列"},
#   "戻り値": {"disagreement": "0 から 1 の不一致"}
# }
def pairwise_disagreement(policies: Sequence[np.ndarray]) -> float:
    n = len(policies)
    if n < 2:
        return 0.0
    total = 0.0
    count = 0
    for i in range(n):
        for j in range(i + 1, n):
            total += 0.5 * float(np.abs(policies[i] - policies[j]).sum())
            count += 1
    return total / count


# {
#   "責務": {"TeacherCommittee": "複数の専門家を重み付きで統合し、RichTarget を作る（Teacher Committee）"},
#   "処理": [
#     "予算内で各専門家を順に評価し、超える専門家は除外して記録する",
#     "重みは較正・過去の強さ・方策の鋭さ（信頼度）の積とする",
#     "重み付き平均で方策と価値を統合し、不一致と信頼度を計算する"
#   ],
#   "引数": {"experts": "専門家の列", "units": "計算予算", "temperature": "soft policy の温度"},
#   "戻り値": {},
#   "フィールド": {"experts": "専門家", "ledger": "計算記録", "skipped": "予算不足で除外した専門家の名前"}
# }
class TeacherCommittee:
    def __init__(self, experts: Sequence[Expert], units: float, temperature: float = 1.0) -> None:
        if not experts:
            raise ValueError("専門家が 1 人もいません")
        if temperature <= 0:
            raise ValueError("温度は正の値です")
        self.experts = list(experts)
        self.ledger = ComputeLedger(units)
        self.temperature = temperature
        self.skipped: List[str] = []

    # {
    #   "責務": {"evaluate": "状態を評価し RichTarget を返す"},
    #   "処理": [
    #     "予算の範囲で専門家を評価して出力を集める",
    #     "信頼度（方策の最大値）と重みを計算し、重み付き平均で統合する",
    #     "不一致・価値の標準偏差・WDL・regret を作る"
    #   ],
    #   "引数": {"state": "特権状態"},
    #   "戻り値": {"target": "RichTarget"},
    #   "エラー": {"ValueError": "専門家の方策長が揃わない、または有効な専門家が無い"}
    # }
    def evaluate(self, state: Any) -> RichTarget:
        outputs: List[ExpertOutput] = []
        for expert in self.experts:
            remaining = self.ledger.remaining()
            out = expert.evaluate(state, remaining)
            if out.cost > remaining + 1e-12:
                self.skipped.append(expert.name)
                continue
            self.ledger.consume(out.name, out.cost)
            outputs.append(out)
        if not outputs:
            raise ValueError("有効な専門家がいません（予算不足で全員除外）")
        dim = outputs[0].policy.shape[0]
        if any(o.policy.shape[0] != dim for o in outputs):
            raise ValueError("専門家の方策の長さが揃っていません")
        confidences = np.array([float(o.policy.max()) for o in outputs])
        weights = np.array([o.calibration * o.historical_strength for o in outputs]) * confidences
        if weights.sum() <= 0:
            weights = np.ones(len(outputs))
        weights = weights / weights.sum()
        policies = [o.policy for o in outputs]
        mixed = sum(w * p for w, p in zip(weights, policies))
        mixed = mixed / mixed.sum()
        value_list = np.array([o.value for o in outputs])
        value = float(np.dot(weights, value_list))
        disagreement = pairwise_disagreement(policies)
        confidence = float(np.dot(weights, confidences)) * (1.0 - disagreement)
        soft = soften(mixed, self.temperature)
        best = int(np.argmax(mixed))
        win = (1.0 + value) / 2.0
        wdl = (win, 0.0, 1.0 - win)
        return RichTarget(
            soft_policy=soft,
            value=value,
            wdl=wdl,
            regret=mixed.max() - mixed,
            teacher_confidence=min(max(confidence, 0.0), 1.0),
            teacher_disagreement=disagreement,
            value_std=float(value_list.std()),
            best_move=best,
            expert_names=tuple(o.name for o in outputs),
            compute_units=float(sum(o.cost for o in outputs)),
        )


# {
#   "責務": {"distill_weight": "教師の信頼度と不一致から target の学習重みを作る"},
#   "処理": ["信頼度 × (1 - 不一致) を下限付きで返す"],
#   "引数": {"target": "RichTarget", "floor": "下限（0 から 1）"},
#   "戻り値": {"weight": "学習重み"}
# }
def distill_weight(target: RichTarget, floor: float = 0.1) -> float:
    if not 0.0 <= floor <= 1.0:
        raise ValueError("下限は 0 から 1 です")
    return max(floor, target.teacher_confidence * (1.0 - target.teacher_disagreement))


__all__ = [
    "BudgetExceeded",
    "ExpertOutput",
    "Expert",
    "ComputeLedger",
    "RichTarget",
    "TeacherCommittee",
    "soften",
    "pairwise_disagreement",
    "distill_weight",
]
