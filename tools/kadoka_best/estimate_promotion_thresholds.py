#!/usr/bin/env python3
# {"責務": "昇格評価の既定値(min_overall_delta・max_matchup_drop・min_lower_bound)を合成データで比較推定する(Issue #50)"}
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


# {"責務": "勝ちと引き分けを標本化し、C++ の実装と同じ式で得点率と分散を返す", "引数": {"rng": "乱数", "p": "真の得点率"},
# "戻り値": ["得点率と、勝敗0.5局ずつを足した標本平均の分散"]}
def sample_with_variance(rng, p):
    wins = draws = 0
    for _ in range(GAMES):
        x = rng.random()
        if x < p - DRAW / 2:
            wins += 1
        elif x < p + DRAW / 2:
            draws += 1
    smoothed_mean = (wins + 0.5 + 0.5 * draws) / (GAMES + 1)
    second = (wins + 0.5 + 0.25 * draws) / (GAMES + 1)
    return (wins + 0.5 * draws) / GAMES, (second - smoothed_mean**2) / GAMES


# {"責務": "平均差0.01・最悪差-0.10に加える片側下限を比較する",
# "処理": ["相手3件(必須区分だけ)と6件で指標を出す", "両方で最大値との差が0.01以内の下限のうち最も厳しい値を選ぶ"],
# "引数": {"rng": "乱数"}, "戻り値": ["選んだ下限"]}
def estimate_lower_bound(rng):
    bounds = (-0.05, -0.04, -0.035, -0.03, -0.025, -0.02, -0.015, -0.01, 0.0)
    accepted = set(bounds)
    for count in (3, 6):
        trials = {}
        for name, deltas in SCENARIOS.items():
            picked = deltas[: count - 1] + deltas[-1:]
            rows = []
            for _ in range(2000):
                score, variance = sample_with_variance(rng, 0.5 + picked[0])
                observed = [score - 0.5]
                for d in picked[1:]:
                    c, cv = sample_with_variance(rng, 0.5 + d)
                    b, bv = sample_with_variance(rng, 0.5)
                    observed.append(c - b)
                    variance += cv + bv
                mean = sum(observed) / count
                rows.append((mean, min(observed), mean - 1.645 * math.sqrt(variance) / count))
            trials[name] = rows
        scores = {}
        for bound in bounds:
            rate = {
                n: sum(m >= 0.01 and w >= -0.10 and l >= bound for m, w, l in t) / len(t) for n, t in trials.items()
            }
            scores[bound] = rate["good"] - (rate["worse"] + rate["targeted"] + rate["collapse"]) / 3
            print(f"opponents={count} bound={bound} score={scores[bound]:.3f} " + str({k: round(v, 2) for k, v in rate.items()}))
        accepted &= {b for b in bounds if scores[b] >= max(scores.values()) - 0.01}
    return max(accepted)


# {"責務": "閾値の格子を比較し、良い候補の昇格率から悪い候補の昇格率平均を引いた値が最大の組を表示し、片側下限を推定する"}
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
    print(f"min_lower_bound={estimate_lower_bound(random.Random(50))}")


if __name__ == "__main__":
    main()
