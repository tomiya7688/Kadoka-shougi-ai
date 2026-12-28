"""自己対局（#397）。最新・過去の強い世代・多様な相手・exploiter を混ぜ、探索の訪問分布を教師にした記録を作る。"""

from __future__ import annotations

from typing import Any, Dict, List, Mapping, Optional, Sequence, Tuple

import numpy as np

from .ports import Evaluator, PositionCore, SearchBudget, SearchStrategy
from .puct import PuctSearch

# 相手の種類の混合比（仮の値、#397）
OPPONENT_RATIOS: Dict[str, float] = {"current": 0.5, "historical": 0.3, "diverse": 0.1, "exploiter": 0.1}
MAX_PLIES = 320  # 打ち切りの手数。超えたら引き分けにする。仮の値、#397
TEMPERATURE_PLIES = 30  # 訪問回数に比例して手を選ぶ序盤の手数。仮の値、#397
FLIP = {"win": "loss", "draw": "draw", "loss": "win"}


# {
#   "責務": {"choose_opponent": "相手の母集団から 1 つ選ぶ"},
#   "処理": [
#     "空でない種類だけの混合比を合計 1 に直して種類を引き、その中から一様に選ぶ",
#     "どれも無ければ ValueError にする"
#   ],
#   "引数": {"population": "種類から相手（名前と Evaluator の組）の列への辞書", "rng": "numpy の乱数"},
#   "戻り値": {"choice": "(種類, 名前, Evaluator)"}
# }
def choose_opponent(
    population: Mapping[str, Sequence[Tuple[str, Evaluator]]], rng: np.random.Generator
) -> Tuple[str, str, Evaluator]:
    kinds = [k for k in OPPONENT_RATIOS if population.get(k)]
    if not kinds:
        raise ValueError("相手の母集団が空です")
    ratios = np.array([OPPONENT_RATIOS[k] for k in kinds])
    kind = kinds[int(rng.choice(len(kinds), p=ratios / ratios.sum()))]
    name, evaluator = population[kind][int(rng.integers(len(population[kind])))]
    return kind, name, evaluator


# {
#   "責務": {"play_game": "1 局指して学習データを作る"},
#   "処理": [
#     "手番ごとの Evaluator で探索し、序盤は訪問分布から引き、以降は最多の手を指す",
#     "訪問分布を教師にし、出典と教師の由来を付ける",
#     "終局（または手数の上限で引き分け）の後、各件の手番から見た結果を書く",
#     "探索できず訪問が空の手番は記録しない"
#   ],
#   "引数": {
#     "core": "PositionCore",
#     "start": "開始の状態",
#     "players": "(先に指す側, 後に指す側) の Evaluator",
#     "simulations": "1 手の回数",
#     "seed": "乱数の種",
#     "search": "SearchStrategy",
#     "max_plies": "打ち切りの手数"
#   },
#   "戻り値": {"samples": "学習データの列（train.validate_sample を通る形）"}
# }
def play_game(
    core: PositionCore,
    start: Any,
    players: Tuple[Evaluator, Evaluator],
    simulations: int,
    seed: int,
    search: Optional[SearchStrategy] = None,
    max_plies: int = MAX_PLIES,
) -> List[Dict[str, Any]]:
    strategy = search or PuctSearch()
    rng = np.random.default_rng(seed)
    state, samples, sides, ply = start, [], [], 0
    while core.outcome(state) is None and ply < max_plies:
        legal = list(core.legal_moves(state))
        result = strategy.search(core, state, players[ply % 2], SearchBudget(simulations))
        total = sum(result.visits.values())
        move = result.move
        if total:
            policy = {m: v / total for m, v in result.visits.items() if v}
            samples.append(
                {
                    "sfen": core.sfen(state),
                    "legal": legal,
                    "policy": policy,
                    "provenance": "self_play",
                    "target": "search_visits",
                    "ply": ply,
                }
            )
            sides.append(ply % 2)
            if ply < TEMPERATURE_PLIES:
                moves = list(policy)
                p = np.array([policy[m] for m in moves])
                move = moves[int(rng.choice(len(moves), p=p / p.sum()))]
        state = core.apply(state, move)
        ply += 1
    # 最後の結果は、次に指す側（ply % 2）から見た値
    last = core.outcome(state) or "draw"
    for record, side in zip(samples, sides):
        record["result"] = last if side == ply % 2 else FLIP[last]
    return samples
