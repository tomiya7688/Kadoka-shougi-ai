"""PUCT の基準探索器（SearchStrategy の実装、#397）。

ResNet の方策を事前確率、価値を葉の評価にする。乱数は使わず、同点は合法手の並び順の先頭を選ぶ。
共通の探索器（#382）が用意できたら、この実装と差し替える。
"""

from __future__ import annotations

import math
import time
from typing import Any, List, Optional

import torch

from .action import action_index
from .features import encode_sfen
from .model import CrystalNet
from .ports import Evaluator, PositionCore, SearchBudget, SearchResult

OUTCOME_VALUE = {"win": 1.0, "draw": 0.0, "loss": -1.0}
C_PUCT = 1.5  # 探索の広さの係数。仮の値、#397


# {
#   "責務": {"CrystalEvaluator": "CrystalNet を Evaluator の口に合わせる"},
#   "フィールド": {"model": "評価状態の CrystalNet", "device": "推論に使う装置"}
# }
class CrystalEvaluator:
    # {"責務": {"__init__": "モデルを評価状態にして持つ"}, "処理": ["パラメータの装置を覚える"], "引数": {"model": "CrystalNet"}, "戻り値": []}
    def __init__(self, model: CrystalNet) -> None:
        self.model = model.eval()
        self.device = next(model.parameters()).device

    # {
    #   "責務": {"evaluate": "合法手だけの事前確率と価値を返す"},
    #   "処理": ["空または重複の合法手は ValueError にする", "合法手のロジットで softmax をとり、WDL は勝率 - 負率にする"],
    #   "引数": {"sfen": "局面の SFEN", "legal": "合法手の USI 一覧"},
    #   "戻り値": {"priors": "確率の列", "value": "-1〜1"}
    # }
    def evaluate(self, sfen, legal):
        if not legal or len(set(legal)) != len(legal):
            raise ValueError("合法手が空か重複があります")
        indices = torch.tensor([action_index(u) for u in legal], device=self.device)
        x = torch.from_numpy(encode_sfen(sfen)).unsqueeze(0).to(self.device)
        with torch.no_grad():
            policy, wdl = self.model(x)
            priors = torch.softmax(policy[0].index_select(0, indices), dim=0)
            prob = torch.softmax(wdl[0], dim=0)
        return priors.tolist(), float(prob[0] - prob[2])


# {
#   "責務": {"_Node": "探索木の 1 局面"},
#   "フィールド": {
#     "state": "Core の状態",
#     "moves": "展開済みの合法手（未展開は None）",
#     "priors": "事前確率",
#     "children": "手ごとの子（未訪問は None）",
#     "visits": "訪問回数",
#     "total": "この局面の手番側から見た価値の和"
#   }
# }
class _Node:
    # {"責務": {"__init__": "未展開の局面を作る"}, "処理": ["値を初期化する"], "引数": {"state": "Core の状態"}, "戻り値": []}
    def __init__(self, state: Any) -> None:
        self.state = state
        self.moves: Optional[List[str]] = None
        self.priors: List[float] = []
        self.children: List[Optional[_Node]] = []
        self.visits = 0
        self.total = 0.0


# {
#   "責務": {"PuctSearch": "PUCT の基準探索器"},
#   "フィールド": {"c_puct": "探索の広さの係数"}
# }
class PuctSearch:
    # {"責務": {"__init__": "係数を持つ"}, "処理": ["係数を保存する"], "引数": {"c_puct": "係数"}, "戻り値": []}
    def __init__(self, c_puct: float = C_PUCT) -> None:
        self.c_puct = c_puct

    # {
    #   "責務": {"_expand": "局面を評価して子の枠を作る"},
    #   "処理": ["終局なら結果の値を返す", "合法手を取り、Evaluator の事前確率を付けて価値を返す"],
    #   "引数": {"core": "PositionCore", "node": "対象", "evaluator": "Evaluator"},
    #   "戻り値": {"value": "node の手番側から見た値"}
    # }
    def _expand(self, core: PositionCore, node: _Node, evaluator: Evaluator) -> float:
        outcome = core.outcome(node.state)
        if outcome is not None:
            return OUTCOME_VALUE[outcome]
        moves = list(core.legal_moves(node.state))
        priors, value = evaluator.evaluate(core.sfen(node.state), moves)
        node.moves, node.priors, node.children = moves, list(priors), [None] * len(moves)
        return value

    # {
    #   "責務": {"_select": "PUCT の値が最大の子の番号を選ぶ"},
    #   "処理": ["子の価値は相手の手番の値なので符号を反転し、事前確率の項を足す", "同点は先頭を選ぶ"],
    #   "引数": {"node": "展開済みの局面"},
    #   "戻り値": {"index": "手の番号"}
    # }
    def _select(self, node: _Node) -> int:
        scale = self.c_puct * math.sqrt(max(node.visits, 1))
        best, best_score = 0, -math.inf
        for i, (prior, child) in enumerate(zip(node.priors, node.children)):
            visits = child.visits if child else 0
            q = -child.total / visits if visits else 0.0
            score = q + scale * prior / (1 + visits)
            if score > best_score:
                best, best_score = i, score
        return best

    # {
    #   "責務": {"search": "予算の範囲で探索し、訪問回数が最大の手を返す"},
    #   "処理": [
    #     "根が終局なら ValueError にする",
    #     "回数・時間・取消のいずれかで止めるまで、選択・展開・符号を反転した逆伝播を繰り返す",
    #     "1 回も探索できなければ事前確率が最大の手を返す"
    #   ],
    #   "引数": {"core": "PositionCore", "state": "根の状態", "evaluator": "Evaluator", "budget": "SearchBudget"},
    #   "戻り値": {"result": "SearchResult"}
    # }
    def search(self, core: PositionCore, state: Any, evaluator: Evaluator, budget: SearchBudget) -> SearchResult:
        if core.outcome(state) is not None:
            raise ValueError("終局の局面は探索できません")
        root = _Node(state)
        root_value = self._expand(core, root, evaluator)
        deadline = None if budget.seconds is None else time.monotonic() + budget.seconds
        done, stop = 0, "simulation_limit"
        while done < budget.simulations:
            if budget.cancelled is not None and budget.cancelled():
                stop = "cancelled"
                break
            if deadline is not None and time.monotonic() >= deadline:
                stop = "time_limit"
                break
            node, path = root, [root]
            while node.moves is not None:
                i = self._select(node)
                if node.children[i] is None:
                    node.children[i] = _Node(core.apply(node.state, node.moves[i]))
                node = node.children[i]
                path.append(node)
            value = self._expand(core, node, evaluator)
            for visited in reversed(path):
                visited.visits += 1
                visited.total += value
                value = -value
            done += 1
        visits = {m: (c.visits if c else 0) for m, c in zip(root.moves, root.children)} if done else {}
        # max は同点の時に先頭を返す
        if done:
            move = max(root.moves, key=lambda m: visits[m])
            root_value = root.total / root.visits
        else:
            move = root.moves[max(range(len(root.moves)), key=lambda i: root.priors[i])]
        trace = {"simulations": done, "top_prior": max(root.priors)}
        return SearchResult(move=move, value=root_value, visits=visits, stop_reason=stop, trace=trace)
