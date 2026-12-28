"""古い・弱い記録を強いモデルと探索で再評価し、soft target にする（reanalysis、#397）。"""

from __future__ import annotations

from typing import Any, Callable, Dict, List, Optional, Sequence

from .ports import Evaluator, PositionCore, SearchBudget, SearchStrategy
from .puct import PuctSearch


# {
#   "責務": {"reanalyze": "記録の各局面を探索し直して教師分布を置き換える"},
#   "処理": [
#     "SFEN から状態を作る（Core の口の利用者が渡す）",
#     "終局の局面と訪問が空の結果は飛ばす（代わりの教師は作らない）",
#     "訪問分布を教師にし、元の結果と出典は残し、由来・モデルの重みのハッシュ・回数・再評価の価値を記録する",
#     "元の記録は変えない"
#   ],
#   "引数": {
#     "core": "PositionCore",
#     "load": "記録から状態を作る関数",
#     "records": "学習データの列",
#     "evaluator": "強い側の Evaluator",
#     "model_hash": "使ったモデルの重みのハッシュ",
#     "simulations": "1 局面の回数",
#     "search": "SearchStrategy"
#   },
#   "戻り値": {"records": "再評価した学習データの列"}
# }
def reanalyze(
    core: PositionCore,
    load: Callable[[Dict[str, Any]], Any],
    records: Sequence[Dict[str, Any]],
    evaluator: Evaluator,
    model_hash: str,
    simulations: int,
    search: Optional[SearchStrategy] = None,
) -> List[Dict[str, Any]]:
    strategy = search or PuctSearch()
    out: List[Dict[str, Any]] = []
    for record in records:
        state = load(record)
        if core.outcome(state) is not None:
            continue
        result = strategy.search(core, state, evaluator, SearchBudget(simulations))
        total = sum(result.visits.values())
        if not total:
            continue
        updated = dict(record)
        updated.update(
            legal=list(core.legal_moves(state)),
            policy={m: v / total for m, v in result.visits.items() if v},
            target="reanalysis",
            reanalysis={"model_sha256": model_hash, "simulations": simulations, "value": result.value},
        )
        out.append(updated)
    return out
