#!/usr/bin/env python3
# {"責務": "昇格評価の既定値(min_overall_delta と max_matchup_drop)を合成データで比較推定する(Issue #50)"}
import math
import random

# {"責務": "合成シナリオ", "処理": ["相手ごとの候補と公式の真の得点率差を並べる", "先頭は直前Championとの直接対局"]}
SCENARIOS = {
    "good": [0.04] * 6,
    "equal": [0.0] * 6,
    "worse": [-0.04] * 6,
    "targeted": [0.20] + [-0.05] * 5,
    "collapse": [0.08] * 5 + [-0.20],
}
GAMES = 200
DRAW = 0.1


# {"責務": "1相手分の得点率を標本化する", "引数": {"rng": "乱数", "p": "真の得点率"}, "戻り値": ["GAMES局の得点率"]}
def sample(rng, p):
    win = p - DRAW / 2
    total = 0.0
    for _ in range(GAMES):
        x = rng.random()
        total += 1.0 if x < win else (0.5 if x < win + DRAW else 0.0)
    return total / GAMES


# {"責務": "1回の評価を模擬する", "引数": {"rng": "乱数", "deltas": "相手ごとの真の差"}, "戻り値": ["平均差と最悪差"]}
def trial(rng, deltas):
    observed = [sample(rng, 0.5 + deltas[0]) - 0.5]
    observed += [sample(rng, 0.5 + d) - sample(rng, 0.5) for d in deltas[1:]]
    return sum(observed) / len(observed), min(observed)


# {"責務": "閾値の格子を比較し、良い候補の昇格率から悪い候補の昇格率平均を引いた値が最大の組を表示する"}
def main():
    rng = random.Random(50)
    trials = {name: [trial(rng, d) for _ in range(1000)] for name, d in SCENARIOS.items()}
    results = []
    for min_delta in (-0.01, 0.0, 0.005, 0.01, 0.015, 0.02, 0.03):
        for drop in (0.08, 0.10, 0.12, 0.14, 0.16, 0.18, 0.20, 0.25, math.inf):
            rate = {n: sum(m >= min_delta and w >= -drop for m, w in t) / len(t) for n, t in trials.items()}
            bad = (rate["worse"] + rate["targeted"] + rate["collapse"]) / 3
            results.append((rate["good"] - bad, min_delta, drop, rate))
    results.sort(key=lambda r: r[0], reverse=True)
    for score, min_delta, drop, rate in results[:6]:
        print(f"score={score:.3f} min_delta={min_delta} drop={drop} " + str({k: round(v, 2) for k, v in rate.items()}))


if __name__ == "__main__":
    main()
