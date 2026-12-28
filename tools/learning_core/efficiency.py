"""効率の Pareto フロンティアを求める補助（山の上のプロペラスライム、Issue #399）。

強さ（大きいほど良い）と計算コスト（小さいほど良い）の組から、どの構成も上回られない候補だけを残す。
Efficiency Champion の選定で、単純な比率だけでなく Pareto 集合も保存するために使う。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Iterable, List


# {
#   "責務": {"EfficiencyPoint": "1 構成の強さとコストを表す"},
#   "フィールド": {
#     "name": "構成の名前",
#     "strength": "強さ（Elo など。大きいほど良い）",
#     "cost": "計算コスト（ms・GFLOP・MB など。小さいほど良い）"
#   },
#   "補足": ["cost は正の有限値である必要がある（Issue #399）"]
# }
@dataclass(frozen=True)
class EfficiencyPoint:
    name: str
    strength: float
    cost: float


# {
#   "責務": {"_dominates": "a が b を Pareto で上回るかを判定する（Issue #399）"},
#   "処理": ["強さが a 以上かつコストが a 以下で、どちらか一方が厳密に良い時だけ真"],
#   "引数": {"a": "比べる側の点", "b": "比べられる側の点"},
#   "戻り値": {"dominates": "a が b を上回る時 True"}
# }
def _dominates(a: EfficiencyPoint, b: EfficiencyPoint) -> bool:
    no_worse = a.strength >= b.strength and a.cost <= b.cost
    strictly_better = a.strength > b.strength or a.cost < b.cost
    return no_worse and strictly_better


# {
#   "責務": {"pareto_frontier": "上回られない構成だけを入力の順序のまま返す（Issue #399）"},
#   "処理": ["コストが正の有限値か検査する", "他のどの点にも上回られない点を残す"],
#   "引数": {"points": "EfficiencyPoint の列"},
#   "戻り値": {"frontier": "Pareto フロンティアに残った点の列（入力の順序を保つ）"},
#   "エラー": {"ValueError": "cost が正の有限値でない、または強さが有限値でない"}
# }
def pareto_frontier(points: Iterable[EfficiencyPoint]) -> List[EfficiencyPoint]:
    items = list(points)
    for p in items:
        if not (math.isfinite(p.cost) and p.cost > 0.0):
            raise ValueError(f"cost は正の有限値である必要があります: {p.name}")
        if not math.isfinite(p.strength):
            raise ValueError(f"strength は有限値である必要があります: {p.name}")
    return [p for p in items if not any(_dominates(q, p) for q in items if q is not p)]
