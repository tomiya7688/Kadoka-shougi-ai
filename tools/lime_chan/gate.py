"""昇格の判定（5 つの集合の汎化 gate と、同一計算量の A/B）を行う（Issue #310）。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Sequence

from manifest import DEFAULT_SETTINGS, GATE_SETS


# {
#   "責務": {"GateError": "昇格判定の入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"GateError": "対局数・値が不正、または有限でないとき送出される"}
# }
class GateError(ValueError):
    pass


# {
#   "責務": {"SetResult": "1 つの集合について、候補と基準の指標を保持する"},
#   "フィールド": {
#     "name": "集合の名前（GATE_SETS のいずれか）",
#     "candidate": "候補の指標",
#     "baseline": "基準（今の採用版）の指標",
#     "higher_is_better": "大きいほど良い指標なら True"
#   }
# }
@dataclass(frozen=True)
class SetResult:
    name: str
    candidate: float
    baseline: float
    higher_is_better: bool = True


# {
#   "責務": {"ABResult": "同一計算量の A/B の対局結果（勝ち、引き分け、対局数、計算量）を保持する"},
#   "フィールド": {
#     "candidate_wins": "候補の勝ち数",
#     "draws": "引き分け数（0.5 勝ちとして数える）",
#     "games": "対局数",
#     "candidate_compute": "候補の計算量",
#     "baseline_compute": "基準の計算量"
#   }
# }
@dataclass(frozen=True)
class ABResult:
    candidate_wins: int
    draws: int
    games: int
    candidate_compute: float
    baseline_compute: float


# {
#   "責務": {"same_compute_ab": "同一計算量の A/B で、候補が基準を上回るかを判定する"},
#   "処理": [
#     "計算量が両方とも一致するか検査する（一致しなければ不採用）",
#     "対局数が最少対局数に満たなければ判定しない（不採用）",
#     "得点率（勝ち + 引き分けの半分）が最低勝率以上なら採用"
#   ],
#   "引数": {"result": "ABResult", "min_games": "最少対局数（省略時は DEFAULT_SETTINGS）", "min_win_rate": "最低の得点率（省略時は DEFAULT_SETTINGS）"},
#   "戻り値": {"decision": "accept または reject", "reason": "判定の理由"},
#   "エラー": {"GateError": "勝ち・引き分けの数が不正、計算量が負・有限でないとき"}
# }
def same_compute_ab(result: ABResult, min_games: int | None = None, min_win_rate: float | None = None) -> dict[str, str]:
    games_floor = DEFAULT_SETTINGS["ab_min_games"] if min_games is None else min_games
    rate_floor = DEFAULT_SETTINGS["ab_min_win_rate"] if min_win_rate is None else min_win_rate
    if result.candidate_wins < 0 or result.draws < 0 or result.games < 0:
        raise GateError("勝ち、引き分け、対局数は 0 以上で指定してください")
    if result.candidate_wins + result.draws > result.games:
        raise GateError("勝ちと引き分けの合計が対局数を超えています")
    for value in (result.candidate_compute, result.baseline_compute):
        if not math.isfinite(value) or value < 0:
            raise GateError("計算量は 0 以上の有限な数で指定してください")
    if result.candidate_compute != result.baseline_compute:
        return {"decision": "reject", "reason": "計算量が一致しないため、同一計算量の比較にならない"}
    if result.games < games_floor:
        return {"decision": "reject", "reason": f"対局数が最少の {games_floor} に満たない（判定不能）"}
    rate = (result.candidate_wins + 0.5 * result.draws) / result.games
    if rate >= rate_floor:
        return {"decision": "accept", "reason": f"得点率 {rate:.3f} が最低の {rate_floor} 以上"}
    return {"decision": "reject", "reason": f"得点率 {rate:.3f} が最低の {rate_floor} 未満"}


# {
#   "責務": {"promotion_decision": "5 つの集合と A/B の結果から、昇格か不採用かを決める"},
#   "処理": [
#     "5 つの集合がすべて揃っているか検査する（足りなければ判定不能として不採用）",
#     "どの集合も、基準より許容幅を超えて悪化していないか検査する",
#     "held-out の変種で、最低の改善量以上に改善しているか検査する（難例だけの改善は成功にしない）",
#     "同一計算量の A/B が採用か検査する",
#     "すべて満たすときだけ昇格にする"
#   ],
#   "引数": {
#     "results": "SetResult の一覧",
#     "ab": "同一計算量の A/B の結果（省略可。省略時は不採用）",
#     "tolerance": "悪化を許す幅（省略時は DEFAULT_SETTINGS の regression_tolerance）",
#     "min_gain": "held-out の最低改善量（省略時は DEFAULT_SETTINGS の heldout_min_gain）"
#   },
#   "戻り値": {"decision": "promote または reject", "reasons": "判定の理由の一覧"},
#   "エラー": {"GateError": "同じ集合が重複したとき、または指標が有限でないとき"}
# }
def promotion_decision(
    results: Sequence[SetResult],
    ab: ABResult | None = None,
    tolerance: float | None = None,
    min_gain: float | None = None,
) -> dict[str, object]:
    allowance = DEFAULT_SETTINGS["regression_tolerance"] if tolerance is None else tolerance
    gain_floor = DEFAULT_SETTINGS["heldout_min_gain"] if min_gain is None else min_gain
    names = [item.name for item in results]
    if len(set(names)) != len(names):
        raise GateError("同じ集合が重複しています")
    reasons: list[str] = []
    missing = [name for name in GATE_SETS if name not in names]
    if missing:
        return {"decision": "reject", "reasons": [f"判定不能: 集合が不足しています {missing}"]}
    by_name = {item.name: item for item in results}
    for name in GATE_SETS:
        item = by_name[name]
        if not all(math.isfinite(v) for v in (item.candidate, item.baseline)):
            raise GateError(f"{name} の指標は有限な数で指定してください")
        delta = item.candidate - item.baseline if item.higher_is_better else item.baseline - item.candidate
        if delta < -allowance:
            reasons.append(f"{name} が基準より悪化した（{delta:+.4f}）")
    heldout = by_name["heldout_mutation"]
    gain = heldout.candidate - heldout.baseline if heldout.higher_is_better else heldout.baseline - heldout.candidate
    if gain < gain_floor:
        reasons.append(f"held-out の変種で最低の改善量 {gain_floor} に満たない（{gain:+.4f}）")
    if ab is None:
        reasons.append("同一計算量の A/B の結果が無い")
    else:
        verdict = same_compute_ab(ab)
        if verdict["decision"] != "accept":
            reasons.append(f"A/B: {verdict['reason']}")
    if reasons:
        return {"decision": "reject", "reasons": reasons}
    return {"decision": "promote", "reasons": ["5 つの集合と A/B の条件を満たした"]}
