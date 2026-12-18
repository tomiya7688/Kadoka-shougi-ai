"""完全情報の小さなゲーム（三目並べ）。反実仮想学習の検証用の標本生成と対局評価に使う。

厳密な minimax の値で「選ばなかった手の評価」を作る（実戦の Engine の探索値の代わり。出所は exact_minimax / noisy_shallow）。
学習器はこの規則を知らない。ここで作るのは配列だけ（Game Adapter の代わりではない）。
"""

from __future__ import annotations

from functools import lru_cache
from typing import Callable, Dict, List, Tuple

import numpy as np

from .counterfactual import CounterfactualDataset

LINES = ((0, 1, 2), (3, 4, 5), (6, 7, 8), (0, 3, 6), (1, 4, 7), (2, 5, 8), (0, 4, 8), (2, 4, 6))
SOURCES = ["exact_minimax", "noisy_shallow"]


# {"責務": {"winner": "盤面の勝者を返す"}, "処理": ["8本の線を調べる"], "引数": {"board": "9個のタプル（0 空、1 X、2 O）"}, "戻り値": {"w": "0 なし、1 X、2 O"}}
def winner(board: Tuple[int, ...]) -> int:
    for a, b, c in LINES:
        if board[a] != 0 and board[a] == board[b] == board[c]:
            return board[a]
    return 0


# {"責務": {"legal_moves": "空きマスを返す"}, "処理": ["勝敗が付いていなければ空きマス"], "引数": {"board": "盤面"}, "戻り値": {"moves": "手の一覧"}}
def legal_moves(board: Tuple[int, ...]) -> List[int]:
    if winner(board) != 0:
        return []
    return [i for i, v in enumerate(board) if v == 0]


# {"責務": {"to_move": "手番（1 X、2 O）を返す"}, "処理": ["石の数で決める"], "引数": {"board": "盤面"}, "戻り値": {"p": "1 か 2"}}
def to_move(board: Tuple[int, ...]) -> int:
    return 1 if board.count(1) == board.count(2) else 2


# {
#   "責務": {"value": "手番側から見た厳密な値（勝ち 1、引き分け 0、負け -1）を返す"},
#   "処理": ["勝敗が付いていれば直前の手番の勝ちなので -1", "空きが無ければ 0", "各手の値の符号反転の最大"],
#   "引数": {"board": "盤面"},
#   "戻り値": {"v": "-1, 0, 1"}
# }
@lru_cache(maxsize=None)
def value(board: Tuple[int, ...]) -> int:
    if winner(board) != 0:
        return -1
    moves = legal_moves(board)
    if not moves:
        return 0
    p = to_move(board)
    return max(-value(board[:m] + (p,) + board[m + 1:]) for m in moves)


# {"責務": {"q_values": "各合法手の厳密な値（手番側視点）を返す"}, "処理": ["手を打った後の値を反転する"], "引数": {"board": "盤面"}, "戻り値": {"q": "手 -> 値"}}
def q_values(board: Tuple[int, ...]) -> Dict[int, int]:
    p = to_move(board)
    return {m: -value(board[:m] + (p,) + board[m + 1:]) for m in legal_moves(board)}


# {"責務": {"features": "手番側の視点の特徴（自分・相手・空きの3面）を平坦にして返す"}, "処理": ["自分の石・相手の石・空きの0/1"], "引数": {"board": "盤面"}, "戻り値": {"x": "(27,)"}}
def features(board: Tuple[int, ...]) -> np.ndarray:
    p = to_move(board)
    mine = [1.0 if v == p else 0.0 for v in board]
    theirs = [1.0 if v not in (0, p) else 0.0 for v in board]
    empty = [1.0 if v == 0 else 0.0 for v in board]
    return np.array(mine + theirs + empty, dtype=np.float32)


# {
#   "責務": {"generate_dataset": "弱い行動方策（ε の確率でランダム）の自己対局から、反実仮想データを作る"},
#   "処理": [
#     "行動方策で1局ずつ打つ（ε で乱択、それ以外は厳密な最善手のうち先頭）",
#     "各局面で、各候補を探索率 explore_rate で評価する（厳密値、または noise_std の雑音付きの浅い評価）",
#     "実際の手の値は常に評価する（観測した手は評価できる前提）",
#     "対局後に、手番側の視点の結果を各局面へ付ける"
#   ],
#   "引数": {"games": "対局数", "epsilon": "乱択の確率", "explore_rate": "実際の手以外の候補を評価する確率", "noisy_share": "雑音付きの浅い評価にする割合", "noise_std": "雑音の標準偏差", "seed": "乱数の種"},
#   "戻り値": {"ds": "CounterfactualDataset"}
# }
def generate_dataset(
    games: int, epsilon: float, explore_rate: float, noisy_share: float, noise_std: float, seed: int
) -> CounterfactualDataset:
    rng = np.random.default_rng(seed)
    xs, legals, actuals, qs, confs, srcs, depths, outcomes = [], [], [], [], [], [], [], []
    for _ in range(games):
        board: Tuple[int, ...] = (0,) * 9
        records = []
        while legal_moves(board):
            moves = legal_moves(board)
            qv = q_values(board)
            if rng.random() < epsilon:
                actual = int(rng.choice(moves))
            else:
                best = max(qv.values())
                actual = [m for m in moves if qv[m] == best][0]
            q = np.full(9, np.nan, dtype=np.float32)
            conf = np.zeros(9, dtype=np.float32)
            src = np.full(9, -1, dtype=np.int16)
            dep = np.full(9, -1, dtype=np.int16)
            for m in moves:
                if m != actual and rng.random() >= explore_rate:
                    continue
                if rng.random() < noisy_share:
                    q[m] = float(np.clip(qv[m] + rng.normal(0.0, noise_std), -1.0, 1.0))
                    conf[m] = 0.5
                    src[m] = 1
                    dep[m] = 2
                else:
                    q[m] = float(qv[m])
                    conf[m] = 1.0
                    src[m] = 0
                    dep[m] = 9
            legal = np.zeros(9, dtype=bool)
            legal[moves] = True
            records.append((features(board), legal, actual, q, conf, src, dep, to_move(board)))
            p = to_move(board)
            board = board[:actual] + (p,) + board[actual + 1:]
        w = winner(board)
        for x, legal, actual, q, conf, src, dep, mover in records:
            xs.append(x)
            legals.append(legal)
            actuals.append(actual)
            qs.append(q)
            confs.append(conf)
            srcs.append(src)
            depths.append(dep)
            outcomes.append(0.0 if w == 0 else (1.0 if w == mover else -1.0))
    n = len(xs)
    return CounterfactualDataset(
        game="tic_tac_toe", model_version=f"epsilon={epsilon}", x=np.stack(xs), legal=np.stack(legals),
        actual=np.array(actuals, dtype=np.int64), q=np.stack(qs), confidence=np.stack(confs), source=np.stack(srcs),
        sources=list(SOURCES), depth=np.stack(depths), outcome=np.array(outcomes, dtype=np.float32),
        actual_value=np.full(n, np.nan, dtype=np.float32),
    )


# {
#   "責務": {"play_match": "方策どうしの対局を両席で行い、方策 A の得点率（勝ち 1・引き分け 0.5）を返す"},
#   "処理": ["方策 A が X と O の両方を持つ", "A は greedy なら確率最大の手、そうでなければ確率に従って標本する", "B は常に確率に従って標本する（ランダム相手が毎回同じ手にならないように）", "終局まで進める"],
#   "引数": {"policy_a": "(board) -> 手ごとの確率 (9,)", "policy_b": "同上", "games_per_seat": "席ごとの対局数", "seed": "乱数の種", "greedy": "A が確率の最大の手を選ぶか"},
#   "戻り値": {"score": "A の得点率"}
# }
def play_match(
    policy_a: Callable[[Tuple[int, ...]], np.ndarray],
    policy_b: Callable[[Tuple[int, ...]], np.ndarray],
    games_per_seat: int,
    seed: int,
    greedy: bool = True,
) -> float:
    rng = np.random.default_rng(seed)
    total = 0.0
    count = 0
    for a_is_x in (True, False):
        for _ in range(games_per_seat):
            board: Tuple[int, ...] = (0,) * 9
            while legal_moves(board):
                p = to_move(board)
                a_turn = (p == 1) == a_is_x
                prob = (policy_a if a_turn else policy_b)(board)
                move = int(np.argmax(prob)) if (greedy and a_turn) else int(rng.choice(9, p=prob / prob.sum()))
                board = board[:move] + (p,) + board[move + 1:]
            w = winner(board)
            if w == 0:
                total += 0.5
            elif (w == 1) == a_is_x:
                total += 1.0
            count += 1
    return total / count


# {"責務": {"uniform_policy": "合法手に一様な方策"}, "処理": ["合法手に等しい確率"], "引数": {"board": "盤面"}, "戻り値": {"p": "(9,)"}}
def uniform_policy(board: Tuple[int, ...]) -> np.ndarray:
    p = np.zeros(9)
    p[legal_moves(board)] = 1.0
    return p / p.sum()


# {"責務": {"perfect_policy": "厳密な最善手の一様な方策"}, "処理": ["最大値の手に等しい確率"], "引数": {"board": "盤面"}, "戻り値": {"p": "(9,)"}}
def perfect_policy(board: Tuple[int, ...]) -> np.ndarray:
    qv = q_values(board)
    best = max(qv.values())
    p = np.zeros(9)
    for m, v in qv.items():
        if v == best:
            p[m] = 1.0
    return p / p.sum()


# {
#   "責務": {"all_positions": "初手から到達できる全ての未終局の盤面を返す"},
#   "処理": ["幅優先で展開する"],
#   "引数": {},
#   "戻り値": {"boards": "盤面の一覧"}
# }
def all_positions() -> List[Tuple[int, ...]]:
    seen = {(0,) * 9}
    frontier = [(0,) * 9]
    while frontier:
        nxt = []
        for b in frontier:
            for m in legal_moves(b):
                nb = b[:m] + (to_move(b),) + b[m + 1:]
                if nb not in seen:
                    seen.add(nb)
                    nxt.append(nb)
        frontier = nxt
    return [b for b in seen if legal_moves(b)]


# {
#   "責務": {"optimal_accuracy": "全局面での、方策が厳密な最善手（同値は全部正解）を選ぶ割合を返す"},
#   "処理": ["全局面の特徴と合法手を作る", "方策の最大確率の手が最善手の集合に入るかを数える"],
#   "引数": {"policy_fn": "(x (N,F), legal (N,9)) -> 確率 (N,9)"},
#   "戻り値": {"accuracy": "0〜1"}
# }
def optimal_accuracy(policy_fn: Callable[[np.ndarray, np.ndarray], np.ndarray]) -> float:
    boards = all_positions()
    x = np.stack([features(b) for b in boards])
    legal = np.zeros((len(boards), 9), dtype=bool)
    best_sets = []
    for i, b in enumerate(boards):
        legal[i, legal_moves(b)] = True
        qv = q_values(b)
        top = max(qv.values())
        best_sets.append({m for m, v in qv.items() if v == top})
    pick = policy_fn(x, legal).argmax(axis=1)
    return float(np.mean([pick[i] in best_sets[i] for i in range(len(boards))]))


# {
#   "責務": {"board_from_features": "手番側の視点の特徴から盤面を復元する（再解析で厳密値を引き直すため）"},
#   "処理": ["自分と相手の石の数から手番を決める（同数なら先手）", "先手なら自分=1、後手なら自分=2 として盤面を作る"],
#   "引数": {"x": "features の出力 (27,)"},
#   "戻り値": {"board": "盤面のタプル"}
# }
def board_from_features(x: np.ndarray) -> Tuple[int, ...]:
    mine, theirs = x[:9], x[9:18]
    mover_is_first = int(mine.sum()) == int(theirs.sum())
    mine_id, theirs_id = (1, 2) if mover_is_first else (2, 1)
    return tuple(mine_id if mine[i] > 0.5 else (theirs_id if theirs[i] > 0.5 else 0) for i in range(9))


# {
#   "責務": {"reanalyze_rows": "指定した行の評価値を厳密な値へ置き換える（より強い評価器による再解析の代役）"},
#   "処理": ["行の盤面を復元する", "合法手の全てに厳密値・信頼度 1・出所 exact_minimax を付ける"],
#   "引数": {"ds": "データセット（更新される）", "rows": "再解析する行の番号"},
#   "戻り値": [],
#   "副作用": {"ds": "q・confidence・source・depth を書き換える"}
# }
def reanalyze_rows(ds: CounterfactualDataset, rows: np.ndarray) -> None:
    for r in rows:
        board = board_from_features(ds.x[r])
        for move, v in q_values(board).items():
            ds.q[r, move] = float(v)
            ds.confidence[r, move] = 1.0
            ds.source[r, move] = 0
            ds.depth[r, move] = 9
