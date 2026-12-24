#!/usr/bin/env python3
"""学習時の分岐の揺らぎ（root randomization・top-k・branch depth）を表す部品（標準ライブラリだけ）。

対局 runner（usi_match.py）が、手番エンジンの上位候補から揺らぎを入れて 1 手を選ぶために使います。
揺らぎの既定値は仮の値（#202）のため、この部品は値を持たず、呼び出し側の設定で必ず指定させます。
"""

from __future__ import annotations

import random
from dataclasses import dataclass
from typing import Sequence

# 揺らぎの設定で許す項目名（未知の項目は拒否する）
FLUCTUATION_KEYS = ("root_randomization", "top_k", "branch_depth")


# {
#   "責務": {"FluctuationProfile": "分岐の揺らぎの強さを表す不変の設定"},
#   "フィールド": {
#     "root_randomization": "分岐の手で上位候補から散らす確率（0 以上 1 以下、0 なら決定的）",
#     "top_k": "散らす時に選ぶ候補の数（1 以上。1 なら揺らぎなし）",
#     "branch_depth": "揺らぎを入れる先頭からの手数（0 以上。0 なら揺らぎなし）"
#   },
#   "エラー": {"ValueError": "項目が不足・未知、または範囲外の値の時"},
#   "補足": ["既定値は持たない（仮の値（#202）を部品に埋め込まないため）", "評価時は揺らぎを指定しない（決定的に対局させるため）"]
# }
@dataclass(frozen=True)
class FluctuationProfile:
    root_randomization: float
    top_k: int
    branch_depth: int

    # {
    #   "責務": {"__post_init__": "各項目の範囲を検査する"},
    #   "処理": ["確率が 0 以上 1 以下の実数か確かめる", "top_k が 1 以上の整数か確かめる", "branch_depth が 0 以上の整数か確かめる"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "範囲外・型が違う時"}
    # }
    def __post_init__(self):
        rr = self.root_randomization
        if isinstance(rr, bool) or not isinstance(rr, (int, float)) or not 0.0 <= rr <= 1.0:
            raise ValueError("root_randomization は 0 以上 1 以下の数にしてください")
        if isinstance(self.top_k, bool) or not isinstance(self.top_k, int) or self.top_k < 1:
            raise ValueError("top_k は 1 以上の整数にしてください")
        if isinstance(self.branch_depth, bool) or not isinstance(self.branch_depth, int) or self.branch_depth < 0:
            raise ValueError("branch_depth は 0 以上の整数にしてください")

    # {
    #   "責務": {"from_dict": "設定の辞書から揺らぎの設定を作る"},
    #   "処理": ["未知の項目が無いか確かめる", "3 項目がそろっているか確かめる", "FluctuationProfile を作って範囲を検査する"],
    #   "引数": {"data": "match.fluctuation の辞書"},
    #   "戻り値": {"profile": "検証済みの揺らぎの設定"},
    #   "エラー": {"ValueError": "辞書でない・項目の不足や未知・範囲外の時"}
    # }
    @classmethod
    def from_dict(cls, data):
        if not isinstance(data, dict):
            raise ValueError("fluctuation はオブジェクトにしてください")
        unknown = set(data) - set(FLUCTUATION_KEYS)
        if unknown:
            raise ValueError(f"fluctuation に未知の項目があります: {sorted(unknown)}")
        missing = [k for k in FLUCTUATION_KEYS if k not in data]
        if missing:
            raise ValueError(f"fluctuation の項目が不足しています: {missing}")
        return cls(root_randomization=data["root_randomization"], top_k=data["top_k"], branch_depth=data["branch_depth"])


# {
#   "責務": {"choose_branch_move": "上位候補から揺らぎを入れて 1 手を選ぶ"},
#   "処理": ["候補が空なら None を返す", "手数が branch_depth 以上なら先頭（最善手）を返す", "乱数で確率 root_randomization を引き、外れたら先頭を返す", "当たったら先頭 top_k 件から乱数で 1 手を選ぶ"],
#   "引数": {
#     "candidates": "最善手が先頭の候補手の列（エンジンの MultiPV 順）",
#     "rng": "乱数（呼び出しごとに 1 回引くので、同じ種なら同じ結果になる）",
#     "profile": "揺らぎの設定",
#     "ply_index": "対局の先頭からの手数（0 始まり）"
#   },
#   "戻り値": {"move": "選んだ手。候補が無ければ None"},
#   "補足": ["手数が branch_depth 以上の時は乱数を引かない", "候補は合法手だけを渡す前提（ランナー自身は合法手生成を持たない）"]
# }
def choose_branch_move(candidates: Sequence[str], rng: random.Random, profile: FluctuationProfile, ply_index: int):
    if not candidates:
        return None
    if ply_index >= profile.branch_depth or profile.top_k == 1:
        return candidates[0]
    if rng.random() >= profile.root_randomization:
        return candidates[0]
    pool = list(candidates[: profile.top_k])
    return rng.choice(pool)
