#!/usr/bin/env python3
# {
#   "責務": { "estimate_blame_defaults": "合成した原因距離の分布から、blame の horizon と discount の仮の既定値を推定する（#53）" },
#   "処理": ["原因距離の分布の候補を作る", "設定ごとに Brier 損失の後悔値を求める", "最悪の後悔値が最小の設定を出力する"],
#   "引数": {},
#   "戻り値": { "exit": "常に 0" },
#   "副作用": ["標準出力に上位の設定を書く"],
#   "補足": "分布は実測ではなく仮定です。結果は仮の値（#53）で、実測後に定め直します"
# }
"""blame の horizon と discount を合成分布で推定する（#53）。"""

RATIOS = (0.3, 0.5, 0.7, 0.9, 1.0)
MAX_DELAYS = (2, 4, 6, 8)
HORIZONS = range(1, 13)
DISCOUNTS = tuple(i / 20 for i in range(2, 21))


# {
#   "責務": { "normalized": "距離 1..length に ratio の累乗で重みを付け、合計 1 にする" },
#   "処理": ["ratio^(距離-1) を並べる", "合計で割る"],
#   "引数": { "ratio": "1手遡るごとの割合", "length": "距離の最大値" },
#   "戻り値": { "weights": "距離 1 から順の重み。配分の規則は assign_blame と同じ" }
# }
def normalized(ratio: float, length: int) -> list[float]:
    weights = [ratio**i for i in range(length)]
    total = sum(weights)
    return [w / total for w in weights]


# {
#   "責務": { "brier_loss": "原因距離の分布に対する配分の期待 Brier 損失を求める" },
#   "処理": ["短い方を 0 で埋める", "sum(s^2) - 2*sum(s*p) + 1 を計算する"],
#   "引数": { "shares": "設定が作る配分", "truth": "原因距離の確率分布" },
#   "戻り値": { "loss": "小さいほど良い。真の分布と一致する配分で最小になる" }
# }
def brier_loss(shares: list[float], truth: list[float]) -> float:
    cross = sum(s * p for s, p in zip(shares, truth))
    return sum(s * s for s in shares) - 2.0 * cross + 1.0


# {
#   "責務": { "rank_configs": "全設定を、分布の候補に対する最悪後悔値と平均後悔値で順位付けする" },
#   "処理": ["分布ごとの最小損失を求める", "設定ごとの後悔値（損失 - 最小損失）を集める", "最悪値、平均値の順に並べる"],
#   "引数": {},
#   "戻り値": { "ranking": "(最悪後悔値, 平均後悔値, horizon, discount) の昇順の一覧" }
# }
def rank_configs() -> list[tuple[float, float, int, float]]:
    truths = [normalized(q, h) for q in RATIOS for h in MAX_DELAYS]
    configs = [(h, d) for h in HORIZONS for d in DISCOUNTS]
    losses = {c: [brier_loss(normalized(c[1], c[0]), t) for t in truths] for c in configs}
    best = [min(column) for column in zip(*losses.values())]
    ranking = []
    for (horizon, discount), row in losses.items():
        regrets = [loss - low for loss, low in zip(row, best)]
        ranking.append((max(regrets), sum(regrets) / len(regrets), horizon, discount))
    return sorted(ranking)


if __name__ == "__main__":
    ranking = rank_configs()
    print("max_regret mean_regret horizon discount")
    for worst, mean, horizon, discount in ranking[:8]:
        print(f"{worst:.4f} {mean:.4f} {horizon} {discount:.2f}")
    for worst, mean, horizon, discount in ranking:
        if (horizon, discount) == (4, 0.5):
            print(f"previous(4, 0.50): {worst:.4f} {mean:.4f}")
    print("by mean regret:", sorted(ranking, key=lambda r: r[1])[:3])
