"""失敗の再発率、高確信の誤り率、回復速度、克服 1 件あたりの計算量を求める（Issue #310 の評価指標）。"""

from __future__ import annotations

import math
from typing import Sequence

from manifest import DEFAULT_SETTINGS


# {
#   "責務": {"recurrence_rate": "新しく出た失敗のうち、克服済みのクラスタに属する割合を求める"},
#   "処理": ["新しい失敗が 0 件なら判定しない", "克服済みのクラスタに属する件数を数える", "件数を全体で割る"],
#   "引数": {"new_cluster_ids": "新しく出た失敗のクラスタ ID の一覧", "resolved_cluster_ids": "克服済みのクラスタ ID の集合"},
#   "戻り値": {"rate": "0 から 1 の再発率。判定できないときは None"},
#   "補足": ["低いほど良い。克服済みの弱点が戻ってきたかを表す"]
# }
def recurrence_rate(new_cluster_ids: Sequence[str], resolved_cluster_ids: set[str]) -> float | None:
    if not new_cluster_ids:
        return None
    hits = sum(1 for cluster_id in new_cluster_ids if cluster_id in resolved_cluster_ids)
    return hits / len(new_cluster_ids)


# {
#   "責務": {"high_confidence_error_rate": "高確信と判定した手のうち、誤った割合を求める"},
#   "処理": [
#     "確信度が閾値以上の標本だけを選ぶ",
#     "そのうち誤った標本の割合を求める"
#   ],
#   "引数": {
#     "samples": "(確信度, 誤ったか) の組の一覧",
#     "threshold": "高確信とみなす下限（省略時は DEFAULT_SETTINGS の high_confidence_threshold）"
#   },
#   "戻り値": {"rate": "0 から 1 の誤り率。高確信の標本が無いときは None"},
#   "エラー": {"ValueError": "確信度が有限でない、または範囲外のとき"}
# }
def high_confidence_error_rate(samples: Sequence[tuple[float, bool]], threshold: float | None = None) -> float | None:
    floor = DEFAULT_SETTINGS["high_confidence_threshold"] if threshold is None else threshold
    picked = []
    for confidence, wrong in samples:
        if not math.isfinite(confidence) or not 0 <= confidence <= 1:
            raise ValueError("確信度は 0 から 1 の有限な数で指定してください")
        if confidence >= floor:
            picked.append(bool(wrong))
    if not picked:
        return None
    return sum(1 for wrong in picked if wrong) / len(picked)


# {
#   "責務": {"recovery_speed": "弱点を克服するまでの周期数の平均を求める"},
#   "処理": ["周期数の一覧が空なら判定しない", "周期数が 0 以上か検査する", "平均を求める"],
#   "引数": {"cycles_to_resolve": "克服までに要した周期数の一覧"},
#   "戻り値": {"speed": "平均の周期数。判定できないときは None"},
#   "エラー": {"ValueError": "負の周期数があるとき"},
#   "補足": ["小さいほど速く回復している"]
# }
def recovery_speed(cycles_to_resolve: Sequence[int]) -> float | None:
    if not cycles_to_resolve:
        return None
    if any(cycles < 0 for cycles in cycles_to_resolve):
        raise ValueError("周期数は 0 以上で指定してください")
    return sum(cycles_to_resolve) / len(cycles_to_resolve)


# {
#   "責務": {"compute_per_fixed_weakness": "克服した弱点 1 件あたりの計算量を求める"},
#   "処理": ["克服件数が 0 なら判定しない", "計算量を件数で割る"],
#   "引数": {"compute_units": "使った計算量（0 以上の有限な数）", "fixed_count": "克服した弱点の件数（0 以上）"},
#   "戻り値": {"per_fixed": "克服 1 件あたりの計算量。克服が無いときは None"},
#   "エラー": {"ValueError": "計算量が負・有限でない、件数が負のとき"}
# }
def compute_per_fixed_weakness(compute_units: float, fixed_count: int) -> float | None:
    if not math.isfinite(compute_units) or compute_units < 0:
        raise ValueError("計算量は 0 以上の有限な数で指定してください")
    if fixed_count < 0:
        raise ValueError("克服件数は 0 以上で指定してください")
    if fixed_count == 0:
        return None
    return compute_units / fixed_count
