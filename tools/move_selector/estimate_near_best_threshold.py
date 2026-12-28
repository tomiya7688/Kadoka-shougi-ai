#!/usr/bin/env python3
# {
#   "責務": "合成データから近似候補の閾値の既定値を推定する",
#   "処理": ["真の評価値と雑音つきスコアを固定seedで作る", "閾値ごとの期待損失を求める", "損失の予算内で最大の閾値を条件ごとに選び、その最小値を返す"],
#   "補足": "スコアは勝率相当（0から1の尺度）を仮定する。実対局の測定値ではない（#55）"
# }
"""NearBestRandomizer の既定閾値を合成データで推定する（Issue #55）。"""

import bisect
import functools
import itertools
import random

SEED = 55
POSITIONS = 4000
# 閾値の探索範囲は 0.000 から 0.100 まで 0.001 刻み。
GRID = [step / 1000 for step in range(101)]
# 予算: 損失が argmax の損失の 1.1 倍以下であること。
LOSS_BUDGET_RATIO = 1.1
# (候補数, 真の評価値のばらつき, スコアの雑音) の全組み合わせ。
SCENARIOS = list(itertools.product((10, 30), (0.05, 0.1, 0.2), (0.02, 0.05)))


# {
#   "責務": "1条件について、閾値ごとの期待損失を求める",
#   "処理": ["局面を固定seedで作る", "閾値内の候補を重みで平均した損失を積算する", "同じ引数の結果は再利用する"],
#   "引数": {"candidates": "候補数", "spread": "真の評価値の標準偏差", "noise": "スコアの雑音の標準偏差", "linear_gap": "真なら差に応じた線形の重み、偽なら一様"},
#   "戻り値": "GRID と同じ順の平均損失の組（常に散らす確率1の場合）"
# }
@functools.lru_cache(maxsize=None)
def expected_losses(candidates, spread, noise, linear_gap=False):
    rng = random.Random(SEED)
    totals = [0.0] * len(GRID)
    for _ in range(POSITIONS):
        values = [rng.gauss(0.0, spread) for _ in range(candidates)]
        ranked = sorted(((v + rng.gauss(0.0, noise), v) for v in values), reverse=True)
        best_value = max(values)
        best_score = ranked[0][0]
        gaps = [best_score - score for score, _ in ranked]
        losses = [best_value - value for _, value in ranked]
        # 累積和により、閾値内の平均を定数時間で求める。
        loss_sum = [0.0, *itertools.accumulate(losses)]
        gap_sum = [0.0, *itertools.accumulate(gaps)]
        cross_sum = [0.0, *itertools.accumulate(g * x for g, x in zip(gaps, losses))]
        for index, threshold in enumerate(GRID):
            count = bisect.bisect_right(gaps, threshold)
            if linear_gap and threshold > 0.0:
                weighted = threshold * loss_sum[count] - cross_sum[count]
                totals[index] += weighted / (threshold * count - gap_sum[count])
            else:
                totals[index] += loss_sum[count] / count
    return tuple(total / POSITIONS for total in totals)


# {
#   "責務": "損失の予算を超えない最大の閾値を求める",
#   "処理": ["閾値0（argmax）の損失を基準にする", "小さい閾値から順に予算内を確かめ、超えた手前で止める"],
#   "引数": {"losses": "GRID と同じ順の平均損失の列"},
#   "戻り値": "予算内の最大の閾値"
# }
def largest_within_budget(losses):
    chosen = GRID[0]
    for threshold, loss in zip(GRID, losses):
        if loss > losses[0] * LOSS_BUDGET_RATIO:
            break
        chosen = threshold
    return chosen


# {
#   "責務": "既定の閾値の推定値を返す",
#   "処理": ["全条件で予算内の最大の閾値を求める", "どの条件でも予算を守れるように最小値を選ぶ"],
#   "戻り値": "推定した閾値"
# }
def estimate_threshold():
    return min(largest_within_budget(expected_losses(*scenario)) for scenario in SCENARIOS)


if __name__ == "__main__":
    for scenario in SCENARIOS:
        print(scenario, largest_within_budget(expected_losses(*scenario)))
    print("default", estimate_threshold())
