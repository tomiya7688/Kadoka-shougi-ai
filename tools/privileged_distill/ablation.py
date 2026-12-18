"""Privilege ablation: どの特権が効いたかを、条件ごとに分けて測る（Issue #316）。

条件は「深い探索のみ」「委員会のみ」「局後再解析のみ」「追加の隠し情報のみ（適用ゲームのみ）」「全部」。
各条件の教師 target を作り、外部の評価関数で強さを測り、計算量あたりの伸びを出します。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Callable, Dict, List, Mapping, Sequence

from .teacher import Expert, RichTarget, TeacherCommittee


# {
#   "責務": {"AblationCase": "特権の組合せ 1 条件（使う専門家・計算予算・隠し情報・再解析の有無）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "name": "条件名", "expert_names": "使う専門家の名前", "units": "計算予算",
#     "use_hidden_info": "隠し情報を教師に見せるか（適用ゲームのみ true にできる）",
#     "use_reanalysis": "局後の結果で再解析するか"
#   }
# }
@dataclass(frozen=True)
class AblationCase:
    name: str
    expert_names: tuple
    units: float
    use_hidden_info: bool = False
    use_reanalysis: bool = False


# {
#   "責務": {"AblationRow": "条件ごとの結果（強さ・計算量・計算量あたりの伸び）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {"name": "条件名", "strength": "外部評価の強さ", "compute_units": "消費した計算量", "strength_per_unit": "計算量あたりの強さ"}
# }
@dataclass(frozen=True)
class AblationRow:
    name: str
    strength: float
    compute_units: float
    strength_per_unit: float


# {
#   "責務": {"run_ablation": "条件ごとに教師 target を作り、強さと計算量を並べる"},
#   "処理": [
#     "条件の専門家だけで TeacherCommittee を作り、状態を順に評価する",
#     "隠し情報を使わない条件では隠し項目を取り除いた状態を見せる",
#     "評価関数で強さを測り、計算量あたりの値を出す"
#   ],
#   "引数": {
#     "cases": "AblationCase の列",
#     "experts": "専門家の名前から専門家への辞書",
#     "states": "教師が見る完全な状態（辞書）の列",
#     "hidden_keys": "隠し情報の項目名",
#     "evaluate": "targets を受けて強さを返す関数",
#     "temperature": "soft policy の温度"
#   },
#   "戻り値": {"rows": "AblationRow の列"},
#   "エラー": {"KeyError": "条件が知らない専門家名を使った"}
# }
def run_ablation(
    cases: Sequence[AblationCase],
    experts: Mapping[str, Expert],
    states: Sequence[Mapping[str, Any]],
    hidden_keys: Sequence[str],
    evaluate: Callable[[AblationCase, List[RichTarget]], float],
    temperature: float = 1.0,
) -> List[AblationRow]:
    rows: List[AblationRow] = []
    for case in cases:
        chosen = [experts[name] for name in case.expert_names]
        committee = TeacherCommittee(chosen, case.units, temperature=temperature)
        targets: List[RichTarget] = []
        for state in states:
            view = state if case.use_hidden_info else {k: v for k, v in state.items() if k not in hidden_keys}
            targets.append(committee.evaluate(view))
        strength = float(evaluate(case, targets))
        spent = committee.ledger.spent
        per_unit = strength / spent if spent > 0 else 0.0
        rows.append(AblationRow(name=case.name, strength=strength, compute_units=spent, strength_per_unit=per_unit))
    return rows


__all__ = ["AblationCase", "AblationRow", "run_ablation"]
