#!/usr/bin/env python3
"""番犬ヌーヌーの coverage の集計と、信頼度（familiarity）の調整（標準ライブラリのみ、#202 の分割 6）。

学習データの対局の列から、局面ごとの visit 回数（同じ対局で同じ局面は 1 回と数える）を集計し、
縄張りの判定（Observation）へ渡す値と、coverage の要約を作ります。
信頼度のしきい値は、リーグ対局の段階ごとの（勝ち数, 対局数）から `tune_familiarity_threshold` で調整できます。
"""

from __future__ import annotations

import dataclasses
import math
from collections.abc import Iterable, Mapping, Sequence

from banken_nunu_territory import FamiliarityPolicy, Observation

# 信頼度しきい値の調整の範囲と 1 回の調整幅。仮の値: #202（実測後に定義）。
HIGH_THRESHOLD_BOUNDS = (0.5, 0.95)
HIGH_THRESHOLD_STEP = 0.05


# 対局の列から局面ごとの visit 回数を数える。同じ対局では同じ局面を 1 回と数える。
# {
#   "責務": {"count_visits": "対局ごとに異なる局面を 1 回ずつ数え、局面の識別子から visit 回数への対応を作る"},
#   "処理": ["対局ごとに局面の識別子の集合を作る", "集合の要素ごとに 1 を足す"],
#   "引数": {"games": "対局の列（各対局は局面の識別子の列）"},
#   "戻り値": {"counts": "局面の識別子から visit 回数への対応"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "空の局面の識別子を含む時"}
# }
def count_visits(games: Iterable[Sequence[str]]) -> dict[str, int]:
    counts: dict[str, int] = {}
    for game in games:
        if any(not position_id for position_id in game):
            raise ValueError("空の局面の識別子があります")
        for position_id in set(game):
            counts[position_id] = counts.get(position_id, 0) + 1
    return counts


# coverage の要約。局面数・十分な visit の局面数・割合を返す。
# {
#   "責務": {"coverage_summary": "局面の visit から、十分に学習された局面の数と割合を求める"},
#   "処理": ["visit が min_coverage 以上の局面を数える", "局面数が 0 なら割合は 0 にする", "割合を小数 6 桁に丸める"],
#   "引数": {"counts": "局面の visit 回数", "policy": "信頼度のしきい値（min_coverage を使う）"},
#   "戻り値": {"summary": "局面数（positions）・十分な局面数（covered）・割合（ratio）の辞書"},
#   "副作用": ["なし"],
#   "エラー": {"なし": "例外は送出しない"}
# }
def coverage_summary(counts: Mapping[str, int], policy: FamiliarityPolicy) -> dict[str, object]:
    positions = len(counts)
    covered = sum(1 for visits in counts.values() if visits >= policy.min_coverage)
    ratio = round(covered / positions, 6) if positions else 0.0
    return {"positions": positions, "covered": covered, "ratio": ratio}


# 縄張りの判定に渡す観測を作る（visit 回数は counts から引く）。
# {
#   "責務": {"make_observation": "局面と経路と anchor からの距離から、coverage 付きの観測を作る"},
#   "処理": ["局面の visit 回数を counts から求める（無い局面は 0）", "Observation にまとめる"],
#   "引数": {
#     "position_id": "現在の局面の識別子", "route": "開始局面からの着手の列",
#     "anchor_distance": "最も近い anchor からの手数", "counts": "局面の visit 回数",
#     "equivalent_anchor_ids": "同型へ合流した anchor の識別子"
#   },
#   "戻り値": {"observation": "縄張りの判定に渡す観測"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "経路の着手が空の文字列を含む時、または距離が負の時"}
# }
def make_observation(
    position_id: str,
    route: Sequence[str],
    anchor_distance: int,
    counts: Mapping[str, int],
    equivalent_anchor_ids: frozenset[str] = frozenset(),
) -> Observation:
    if anchor_distance < 0:
        raise ValueError("anchor_distance は 0 以上が必要です")
    if any(not move for move in route):
        raise ValueError("経路に空の着手があります")
    return Observation(
        position_id=position_id,
        route=tuple(route),
        anchor_distance=anchor_distance,
        coverage_visits=counts.get(position_id, 0),
        equivalent_anchor_ids=equivalent_anchor_ids,
    )


# リーグ対局の結果から、高い信頼度（HIGH）のしきい値を 1 段階だけ調整する。数値の自動調整の入口（#202）。
# {
#   "責務": {"tune_familiarity_threshold": "HIGH の勝率が MEDIUM より高ければしきい値を下げ、低ければ上げる"},
#   "処理": [
#     "どちらかの対局数が 0 なら変えない",
#     "HIGH の勝率が MEDIUM より高ければ step だけ下げ、低ければ上げる（同じなら変えない）",
#     "結果を bounds と low_threshold 以上の範囲に収める"
#   ],
#   "引数": {
#     "policy": "現在の信頼度のしきい値", "high": "HIGH の（勝ち数, 対局数）", "medium": "MEDIUM の（勝ち数, 対局数）",
#     "step": "1 回の調整幅（0 より大きい）", "bounds": "high_threshold の下限と上限の組"
#   },
#   "戻り値": {"policy": "しきい値を調整した新しい FamiliarityPolicy（入力は変えない）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "勝ち数と対局数が不正、step や bounds が不正な時"}
# }
def tune_familiarity_threshold(
    policy: FamiliarityPolicy,
    high: tuple[int, int],
    medium: tuple[int, int],
    step: float = HIGH_THRESHOLD_STEP,
    bounds: tuple[float, float] = HIGH_THRESHOLD_BOUNDS,
) -> FamiliarityPolicy:
    for wins, games in (high, medium):
        if wins < 0 or games < 0 or wins > games:
            raise ValueError("勝ち数と対局数が不正です")
    if not (math.isfinite(step) and step > 0.0):
        raise ValueError("step は 0 より大きい有限値が必要です")
    low_bound, high_bound = bounds
    if not (0.0 <= low_bound <= high_bound <= 1.0):
        raise ValueError("bounds は 0 以上 1 以下で下限が上限以下である必要があります")
    if high[1] == 0 or medium[1] == 0:
        return policy
    high_rate = high[0] / high[1]
    medium_rate = medium[0] / medium[1]
    moved = policy.high_threshold
    if high_rate > medium_rate:
        moved -= step
    elif high_rate < medium_rate:
        moved += step
    # low_threshold 未満にはしない（FamiliarityPolicy の大小関係を保つ）
    clamped = min(high_bound, max(low_bound, policy.low_threshold, moved))
    return dataclasses.replace(policy, high_threshold=clamped)
