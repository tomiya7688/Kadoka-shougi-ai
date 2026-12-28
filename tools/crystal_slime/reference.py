"""Pure/Reference の定義（#397）。共通の登録台帳（#317）へは、この一覧を渡して繋ぐ（未接続）。"""

from __future__ import annotations

from typing import Any, Dict

from .model import CRYSTAL_SIZES
from .ports import Evaluator, PositionCore
from .puct import OUTCOME_VALUE

# 名前ごとの使う出力と探索
PURE_REFERENCES: Dict[str, Dict[str, Any]] = {
    "pure_resnet_policy_v1": {"policy": True, "value": False, "search": "none"},
    "pure_resnet_value_v1": {"policy": False, "value": True, "search": "one_ply"},
    "pure_resnet_policy_value_v1": {"policy": True, "value": True, "search": "one_ply"},
    "pure_resnet_raw_player_v1": {"policy": True, "value": False, "search": "none"},
    "pure_resnet_guided_search_v1": {"policy": True, "value": True, "search": "puct"},
}
for _name, _size in CRYSTAL_SIZES.items():
    PURE_REFERENCES[_name] = {"policy": True, "value": True, "search": "none", **_size}


# {
#   "責務": {"one_ply_move": "1 手先の価値（任意で方策を加える）で手を選ぶ Pure の着手"},
#   "処理": [
#     "各合法手を指し、終局ならその結果、続行なら相手側の価値の符号を反転する",
#     "use_policy なら事前確率を足す",
#     "最大の手を返す（同点は合法手の順）。終局の局面は ValueError"
#   ],
#   "引数": {"core": "PositionCore", "state": "局面", "evaluator": "Evaluator", "use_policy": "方策を加えるか"},
#   "戻り値": {"move": "USI"}
# }
def one_ply_move(core: PositionCore, state: Any, evaluator: Evaluator, use_policy: bool = False) -> str:
    if core.outcome(state) is not None:
        raise ValueError("終局の局面では指せません")
    legal = list(core.legal_moves(state))
    priors = evaluator.evaluate(core.sfen(state), legal)[0] if use_policy else [0.0] * len(legal)
    scores = []
    for move, prior in zip(legal, priors):
        child = core.apply(state, move)
        outcome = core.outcome(child)
        if outcome is not None:
            value = OUTCOME_VALUE[outcome]
        else:
            value = evaluator.evaluate(core.sfen(child), list(core.legal_moves(child)))[1]
        scores.append(prior - value)
    return legal[max(range(len(legal)), key=scores.__getitem__)]
