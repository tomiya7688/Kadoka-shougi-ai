"""same-deploy-compute strength gate: 同じ本番計算量の無特権生徒に対して強いかを判定する（Issue #316）。

判定は未学習の固定条件（held-out の相手と局面）で行い、勝率の Wilson 下限が 0.5 を超えること、
本番計算量が基準以下であること、漏洩検査が全て合格であることを全て満たすときだけ合格にします。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Mapping, Sequence

from privileged_distill.leakage import LeakageResult, all_passed

Z_95 = 1.959963984540054  # 両側 95 % の標準正規分布の分位点


# {
#   "責務": {"GateResult": "ゲートの判定結果と根拠"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "passed": "合格なら true", "win_rate": "勝率", "lower_bound": "勝率の Wilson 95 % 下限",
#     "deploy_units": "ユナの本番計算量", "baseline_units": "基準の本番計算量", "leakage_passed": "漏洩検査の合否", "reasons": "不合格の理由"
#   }
# }
@dataclass(frozen=True)
class GateResult:
    passed: bool
    win_rate: float
    lower_bound: float
    deploy_units: float
    baseline_units: float
    leakage_passed: bool
    reasons: tuple


# {
#   "責務": {"wilson_lower": "勝率の Wilson 95 % 信頼区間の下限を返す"},
#   "処理": ["Wilson の式で下限を計算する"],
#   "引数": {"wins": "勝ち数（0 以上）", "games": "対局数（1 以上）"},
#   "戻り値": {"lower": "下限（0 から 1）"},
#   "エラー": {"ValueError": "対局数が 0、または勝ち数が範囲外"}
# }
def wilson_lower(wins: int, games: int) -> float:
    if games < 1 or not 0 <= wins <= games:
        raise ValueError("勝ち数と対局数の値が不正です")
    p = wins / games
    denom = 1 + Z_95**2 / games
    centre = p + Z_95**2 / (2 * games)
    margin = Z_95 * math.sqrt(p * (1 - p) / games + Z_95**2 / (4 * games * games))
    return max(0.0, (centre - margin) / denom)


# {
#   "責務": {"same_deploy_compute_gate": "同じ本番計算量の無特権生徒に対する強さを判定する"},
#   "処理": [
#     "勝率と Wilson 下限を計算する",
#     "本番計算量が基準以下かを確かめる",
#     "漏洩検査の合否を確かめる",
#     "全て満たす時だけ合格とする"
#   ],
#   "引数": {"wins": "ユナの勝ち数", "games": "対局数", "deploy_units": "ユナの本番計算量", "baseline_units": "基準の本番計算量", "leakage": "漏洩検査の結果"},
#   "戻り値": {"result": "GateResult"}
# }
def same_deploy_compute_gate(
    wins: int,
    games: int,
    deploy_units: float,
    baseline_units: float,
    leakage: Sequence[LeakageResult],
) -> GateResult:
    win_rate = wins / games
    lower = wilson_lower(wins, games)
    leak_ok = all_passed(leakage)
    reasons = []
    if deploy_units > baseline_units:
        reasons.append("本番計算量が基準を超える")
    if not lower > 0.5:
        reasons.append("勝率の下限が 0.5 以下")
    if not leak_ok:
        reasons.append("漏洩検査に不合格がある")
    return GateResult(
        passed=not reasons,
        win_rate=win_rate,
        lower_bound=lower,
        deploy_units=float(deploy_units),
        baseline_units=float(baseline_units),
        leakage_passed=leak_ok,
        reasons=tuple(reasons),
    )


__all__ = ["Z_95", "GateResult", "wilson_lower", "same_deploy_compute_gate"]
