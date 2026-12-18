"""C++ の namida_golem_game_tool が書いた game tree（JSON）の読み込みと、最良応答による搾取可能性。"""

from __future__ import annotations

import json
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Sequence, Union

import numpy as np

KIND_TERMINAL = "T"
KIND_CHANCE = "C"
KIND_DECISION = "D"


# {
#   "責務": {"GameTree": "展開済みの game tree（節点・情報集合）を保持する"},
#   "フィールド": {
#     "name": "ゲーム名", "fingerprint": "C++ 側の game の指紋（artifact と checkpoint の照合に使う）",
#     "adapter_version": "Adapter の版",
#     "kinds": "節点の種類（T/C/D）の配列", "players": "決定節点の手番", "infosets": "決定節点の情報集合番号",
#     "children": "子節点の番号の配列（節点ごと）", "probs": "chance 節点の確率（節点ごと）", "utility": "終局の (P0, P1) 利得",
#     "info_keys": "情報集合キー", "info_players": "情報集合の手番", "info_actions": "情報集合の行動ラベル",
#     "info_nodes": "情報集合に属する決定節点の番号"
#   }
# }
@dataclass
class GameTree:
    name: str
    fingerprint: str
    adapter_version: str
    kinds: List[str]
    players: List[int]
    infosets: List[int]
    children: List[List[int]]
    probs: List[List[float]]
    utility: List[List[float]]
    info_keys: List[str]
    info_players: List[int]
    info_actions: List[List[str]]
    info_nodes: List[List[int]]

    # {"責務": {"max_actions": "全情報集合での行動数の最大値を返す"}, "処理": ["最大を取る"], "引数": {}, "戻り値": {"n": "最大行動数"}}
    def max_actions(self) -> int:
        return max(len(a) for a in self.info_actions)


# {
#   "責務": {"load_tree": "JSON の game tree を読み込む"},
#   "処理": ["JSON を読む", "節点と情報集合の配列に直す", "情報集合ごとの決定節点の一覧を作る"],
#   "引数": {"source": "JSON 文字列、または JSON ファイルのパス"},
#   "戻り値": {"tree": "GameTree"},
#   "エラー": {"ValueError": "JSON が壊れている"}
# }
def load_tree(source: Union[str, Path]) -> GameTree:
    if isinstance(source, str) and source.lstrip().startswith("{"):
        text = source
    else:
        text = Path(source).read_text(encoding="utf-8")
    raw = json.loads(text)
    nodes = raw["nodes"]
    infosets = raw["infosets"]
    info_nodes: List[List[int]] = [[] for _ in infosets]
    for index, node in enumerate(nodes):
        if node["k"] == KIND_DECISION:
            info_nodes[node["i"]].append(index)
    return GameTree(
        name=raw["name"],
        fingerprint=raw["fingerprint"],
        adapter_version=raw["adapter_version"],
        kinds=[n["k"] for n in nodes],
        players=[n["p"] for n in nodes],
        infosets=[n["i"] for n in nodes],
        children=[n["c"] for n in nodes],
        probs=[n["pr"] for n in nodes],
        utility=[n["u"] for n in nodes],
        info_keys=[i["key"] for i in infosets],
        info_players=[i["player"] for i in infosets],
        info_actions=[i["actions"] for i in infosets],
        info_nodes=info_nodes,
    )


# {
#   "責務": {"evaluate_profile": "戦略の組での両プレイヤーの期待利得を返す"},
#   "処理": ["根から再帰で期待利得を求める"],
#   "引数": {"tree": "game tree", "profile": "情報集合ごとの行動確率"},
#   "戻り値": {"values": "(P0, P1) の期待利得"}
# }
def evaluate_profile(tree: GameTree, profile: Sequence[Sequence[float]]) -> np.ndarray:
    memo: Dict[int, np.ndarray] = {}

    def walk(n: int) -> np.ndarray:
        if n in memo:
            return memo[n]
        kind = tree.kinds[n]
        if kind == KIND_TERMINAL:
            value = np.array(tree.utility[n], dtype=np.float64)
        elif kind == KIND_CHANCE:
            value = sum(p * walk(c) for p, c in zip(tree.probs[n], tree.children[n]))
        else:
            sigma = profile[tree.infosets[n]]
            value = sum(float(sigma[a]) * walk(c) for a, c in enumerate(tree.children[n]))
        memo[n] = value
        return value

    return np.asarray(walk(0), dtype=np.float64)


# {
#   "責務": {"best_response_value": "相手の戦略に対する指定プレイヤーの最良応答の期待利得を、情報集合ごとの貪欲法で求める"},
#   "処理": ["相手と偶然の到達確率を前から求める", "情報集合ごとに、属する節点の（到達確率 × 子の最良値）の和が最大の行動を選ぶ", "根の値を返す"],
#   "引数": {"tree": "game tree", "profile": "相手の戦略（自分の情報集合の要素は無視する）", "player": "最良応答を求めるプレイヤー"},
#   "戻り値": {"value": "最良応答の期待利得"},
#   "補足": ["完全記憶の木で正しい。C++ の best_response_value と同じ方法で、別実装として照合に使う"]
# }
def best_response_value(tree: GameTree, profile: Sequence[Sequence[float]], player: int) -> float:
    opponent = 1 - player
    prefix = [0.0] * len(tree.kinds)
    prefix[0] = 1.0
    for n, kind in enumerate(tree.kinds):
        for a, child in enumerate(tree.children[n]):
            w = 1.0
            if kind == KIND_CHANCE:
                w = tree.probs[n][a]
            elif kind == KIND_DECISION and tree.players[n] == opponent:
                w = float(profile[tree.infosets[n]][a])
            prefix[child] = prefix[n] * w
    memo: Dict[int, float] = {}
    chosen: Dict[int, int] = {}

    def decide(info: int) -> None:
        scores = [0.0] * len(tree.info_actions[info])
        for h in tree.info_nodes[info]:
            for a, child in enumerate(tree.children[h]):
                scores[a] += prefix[h] * best(child)
        chosen[info] = int(np.argmax(scores))

    def best(n: int) -> float:
        if n in memo:
            return memo[n]
        kind = tree.kinds[n]
        if kind == KIND_TERMINAL:
            value = tree.utility[n][player]
        elif kind == KIND_CHANCE:
            value = sum(p * best(c) for p, c in zip(tree.probs[n], tree.children[n]))
        elif tree.players[n] == player:
            info = tree.infosets[n]
            if info not in chosen:
                decide(info)
            value = best(tree.children[n][chosen[info]])
        else:
            sigma = profile[tree.infosets[n]]
            value = sum(float(sigma[a]) * best(c) for a, c in enumerate(tree.children[n]))
        memo[n] = value
        return value

    return best(0)


# {
#   "責務": {"exploitability": "戦略の組の搾取可能性（両プレイヤーの最良応答との差の平均）を返す"},
#   "処理": ["期待利得と両プレイヤーの最良応答を求める", "((br0 - v0) + (br1 - v1)) / 2"],
#   "引数": {"tree": "game tree", "profile": "情報集合ごとの行動確率"},
#   "戻り値": {"value": "0 以上の搾取可能性"}
# }
def exploitability(tree: GameTree, profile: Sequence[Sequence[float]]) -> float:
    values = evaluate_profile(tree, profile)
    br0 = best_response_value(tree, profile, 0)
    br1 = best_response_value(tree, profile, 1)
    return float(((br0 - values[0]) + (br1 - values[1])) / 2.0)


# {
#   "責務": {"write_profile": "戦略の組を C++ の game_tool eval が読む形式（情報集合キー<TAB>確率の列）で書く"},
#   "処理": ["情報集合ごとに1行を書く"],
#   "引数": {"tree": "game tree", "profile": "情報集合ごとの行動確率", "path": "書き出し先"},
#   "戻り値": [],
#   "副作用": {"ファイルシステム": "戦略ファイルを書く"}
# }
def write_profile(tree: GameTree, profile: Sequence[Sequence[float]], path: Path) -> None:
    lines = [
        f"{key}\t" + " ".join(repr(float(v)) for v in sigma)
        for key, sigma in zip(tree.info_keys, profile)
    ]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


# {
#   "責務": {"uniform_profile": "全情報集合で一様な戦略の組を返す"},
#   "処理": ["行動数で割る"],
#   "引数": {"tree": "game tree"},
#   "戻り値": {"profile": "情報集合ごとの行動確率"}
# }
def uniform_profile(tree: GameTree) -> List[List[float]]:
    return [[1.0 / len(a)] * len(a) for a in tree.info_actions]
