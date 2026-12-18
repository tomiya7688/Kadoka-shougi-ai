#!/usr/bin/env python3
"""ユキムラの対局成績の統計判定（Issue #305）。得点率の 95% 信頼区間で、採用・不採用・判定不能を決める。"""

from __future__ import annotations

import math

# 両側 95% の標準正規分布の臨界値。
Z95 = 1.959964
# 検出したい最小の得点率の差（#305 本文に数値が無いため、設計で決めた値。doc/ai/yuki/YUKIMURA_NNUE_V1.md §4）。
MIN_DETECTABLE_DELTA = 0.05


# {
#   "責務": {"required_games": "得点率の差 delta を、得点の標準偏差の上限 0.5 のもとで 95% 信頼区間の幅に収めるのに必要な局数を返す"},
#   "処理": ["n = (z * sigma / delta)^2 を求める", "先後入れ替えの組を保つため偶数へ切り上げる"],
#   "引数": {"delta": "検出したい差（0 より大きい）"},
#   "戻り値": {"games": "必要な局数（偶数）"}
# }
def required_games(delta: float = MIN_DETECTABLE_DELTA) -> int:
    if not delta > 0:
        raise ValueError("delta は正の数です")
    n = math.ceil((Z95 * 0.5 / delta) ** 2)
    return n + (n % 2)


# {
#   "責務": {"score_stats": "勝ち・引き分け・負けの局数から、得点率と 95% 信頼区間を求める"},
#   "処理": ["各局の得点（1・0.5・0）の平均と標本分散を求める", "標準誤差から区間を作る"],
#   "引数": {"wins": "勝ち", "draws": "引き分け", "losses": "負け"},
#   "戻り値": {"stats": "games・rate・se・lower・upper を持つ辞書"}
# }
def score_stats(wins: int, draws: int, losses: int) -> dict:
    games = wins + draws + losses
    if games < 2:
        return {"games": games, "rate": 0.5 if games == 0 else (wins + 0.5 * draws) / games, "se": 0.5, "lower": 0.0, "upper": 1.0}
    rate = (wins + 0.5 * draws) / games
    variance = (wins * (1 - rate) ** 2 + draws * (0.5 - rate) ** 2 + losses * (0 - rate) ** 2) / (games - 1)
    se = math.sqrt(variance / games)
    return {"games": games, "rate": rate, "se": se, "lower": rate - Z95 * se, "upper": rate + Z95 * se}


# {
#   "責務": {"verdict": "信頼区間と局数から判定を返す"},
#   "処理": ["局数が足りなければ insufficient_games", "下限が 0.5 を超えれば adopt", "上限が 0.5 未満なら reject", "それ以外は no_significant_difference"],
#   "引数": {"stats": "score_stats の結果", "min_games": "必要な局数"},
#   "戻り値": {"verdict": "判定の名前"}
# }
def verdict(stats: dict, min_games: int) -> str:
    if stats["games"] < min_games:
        return "insufficient_games"
    if stats["lower"] > 0.5:
        return "adopt"
    if stats["upper"] < 0.5:
        return "reject"
    return "no_significant_difference"
