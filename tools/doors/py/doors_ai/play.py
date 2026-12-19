"""Doorsへようこそ（#320）の固定条件の対局: ランダム、直接方策、固定予算探索を同じ最大手数で比べる。

対局は CPU で行う。GPU は未確認のため、この計測を GPU の強さや速さとして扱わない。
"""

from __future__ import annotations

import random
import time
from dataclasses import dataclass
from typing import Any, Callable, Dict, Optional, Tuple

from doors_ai.core import DoorsTool, ModelHandle, direct_policy_move, fixed_budget_search_move, value_only_move
from doors_ai.usi_player import UsiEngine

# 標準の初形の SFEN
START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# 1 局の最大手数。超えたら引き分け。#320 の初期値
MAX_PLIES = 200


# {
#   "責務": {"Player": "1 手を選ぶ方策の名前と、選ぶ関数と、計測の記録を持つ"},
#   "フィールド": {
#     "name": "表示名（random・direct・search_N）",
#     "choose": "局面レコードと乱数から (行動番号, 評価した局面数) を返す関数",
#     "decision_seconds": "1 手ごとの所要時間の記録",
#     "nodes": "1 手ごとの評価局面数の記録"
#   }
# }
@dataclass
class Player:
    name: str
    choose: Callable[[Dict[str, Any], random.Random], Tuple[int, int]]
    decision_seconds: list
    nodes: list


# {
#   "責務": {"random_player": "合法手から一様に 1 手選ぶ基準の方策を作る"},
#   "処理": ["合法手の一覧から乱数で 1 つ選ぶ"],
#   "引数": {},
#   "戻り値": {"player": "Player"},
#   "副作用": "なし"
# }
def random_player() -> Player:
    def choose(record: Dict[str, Any], rng: random.Random) -> Tuple[int, int]:
        return rng.choice(record["legal"]), 1

    return Player("random", choose, [], [])


# {
#   "責務": {"direct_player": "学習済みモデルの方策だけで 1 手選ぶ（Direct Policy Mode）"},
#   "処理": ["direct_policy_move を呼ぶ"],
#   "引数": {"handle": "ModelHandle"},
#   "戻り値": {"player": "Player"},
#   "副作用": "なし"
# }
def direct_player(handle: ModelHandle) -> Player:
    def choose(record: Dict[str, Any], rng: random.Random) -> Tuple[int, int]:
        return direct_policy_move(handle, record), 1

    return Player("direct", choose, [], [])


# {
#   "責務": {"search_player": "固定予算の 1 手先読みで 1 手選ぶ"},
#   "処理": ["fixed_budget_search_move を予算つきで呼ぶ"],
#   "引数": {"handle": "ModelHandle", "budget": "評価する子局面の数（#320 の初期値）"},
#   "戻り値": {"player": "Player"},
#   "副作用": "なし"
# }
def search_player(handle: ModelHandle, budget: int) -> Player:
    def choose(record: Dict[str, Any], rng: random.Random) -> Tuple[int, int]:
        return fixed_budget_search_move(handle, record, budget)

    return Player(f"search_{budget}", choose, [], [])


# {
#   "責務": {"value_only_player": "全合法手の子局面を価値モデルだけで評価して 1 手選ぶ（pure の評価器。#317 の接続口）"},
#   "処理": ["value_only_move を呼ぶ"],
#   "引数": {"handle": "ModelHandle"},
#   "戻り値": {"player": "Player"},
#   "副作用": "なし"
# }
def value_only_player(handle: ModelHandle) -> Player:
    def choose(record: Dict[str, Any], rng: random.Random) -> Tuple[int, int]:
        return value_only_move(handle, record)

    return Player("value_only", choose, [], [])


# {
#   "責務": {"usi_player": "外部 USI エンジンを相手として 1 手選ぶ（#319 の未実装時の同条件の接続口）"},
#   "処理": ["UsiEngine の choose_index を呼ぶ"],
#   "引数": {"engine": "UsiEngine", "name": "表示名"},
#   "戻り値": {"player": "Player"},
#   "副作用": "エンジンへ問い合わせる"
# }
def usi_player(engine: UsiEngine, name: str) -> Player:
    def choose(record: Dict[str, Any], rng: random.Random) -> Tuple[int, int]:
        return engine.choose_index(record), 1

    return Player(name, choose, [], [])


# {
#   "責務": {"play_game": "2 人の方策で 1 局を指し、先手（black）から見た結果を返す"},
#   "処理": [
#     "局面を符号化し、終局なら手番側の負けにする",
#     "手番の方策で手を選び、対応する子局面へ進める",
#     "最大手数を超えたら引き分けにする"
#   ],
#   "引数": {"tool": "DoorsTool", "black": "先手の Player", "white": "後手の Player", "rng": "乱数", "max_plies": "最大手数"},
#   "戻り値": {"result": "+1（先手勝ち）、0（引き分け）、-1（後手勝ち）", "plies": "指した手数", "ended_by": "mate（詰み）か cap（手数上限）"},
#   "副作用": "Player の計測記録に追記する"
# }
def play_game(tool: DoorsTool, black: Player, white: Player, rng: random.Random, max_plies: int = MAX_PLIES) -> Tuple[int, int, str]:
    sfen = START_SFEN
    players = (black, white)
    for ply in range(max_plies):
        record = tool.encode(sfen)
        side = int(record["side"])
        if record["terminal"] or not record["legal"]:
            return (-1 if side == 0 else 1), ply, "mate"
        player = players[side]
        started = time.perf_counter()
        index, nodes = player.choose(record, rng)
        player.decision_seconds.append(time.perf_counter() - started)
        player.nodes.append(nodes)
        child = next(c for c in record["children"] if c["index"] == index)
        sfen = child["sfen"]
    return 0, max_plies, "cap"


# {
#   "責務": {"match": "2 つの方策を、先後を入れ替えて同じ局数だけ対局させ、A 側の成績を返す"},
#   "処理": ["偶数局は A が先手、奇数局は A が後手にする", "各局の結果を A の視点に直して数える", "1 手あたりの時間と評価局面数を平均する"],
#   "引数": {"tool": "DoorsTool", "a": "A の Player", "b": "B の Player", "games": "局数", "seed": "乱数 seed", "max_plies": "最大手数"},
#   "戻り値": {"summary": "wins・draws・losses・score（勝ち 1、引き分け 0.5）・1 手の平均秒・平均評価局面数"},
#   "副作用": "なし（Player の記録は更新される）"
# }
def match(tool: DoorsTool, a: Player, b: Player, games: int, seed: int, max_plies: int = MAX_PLIES) -> Dict[str, Any]:
    rng = random.Random(seed)
    wins = draws = losses = 0
    lengths: list = []
    mate_ends = 0
    for game in range(games):
        a_is_black = game % 2 == 0
        black, white = (a, b) if a_is_black else (b, a)
        result, plies, ended_by = play_game(tool, black, white, rng, max_plies)
        lengths.append(plies)
        mate_ends += ended_by == "mate"
        a_result = result if a_is_black else -result
        if a_result > 0:
            wins += 1
        elif a_result < 0:
            losses += 1
        else:
            draws += 1
    decisions = a.decision_seconds
    return {
        "a": a.name,
        "b": b.name,
        "games": games,
        "wins": wins,
        "draws": draws,
        "losses": losses,
        "score": (wins + 0.5 * draws) / max(1, games),
        "a_decision_ms_mean": (1000.0 * sum(decisions) / len(decisions)) if decisions else None,
        "a_nodes_mean": (sum(a.nodes) / len(a.nodes)) if a.nodes else None,
        "max_plies": max_plies,
        "mate_ends": mate_ends,
        "cap_ends": games - mate_ends,
        "mean_plies": (sum(lengths) / len(lengths)) if lengths else None,
        "device": "cpu（GPU 未確認）",
    }
