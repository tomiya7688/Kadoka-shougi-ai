"""完全情報の反実仮想学習の A/B 実験（三目並べの標本）。結果を JSON で出す。

比べるもの（同じ標本・同じ steps・同じネット）:
  imitation / outcome_imitation（観測した手だけ） vs regret_policy / q_regression（未選択手の評価を使う）。
  後悔優先の再生の有無。再解析（後悔の大きい行を厳密値へ置換）を、同じ件数のランダム行と比べる。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import List, Optional

import numpy as np

from . import tictactoe as ttt
from .core import load_learning_core
from .counterfactual import CounterfactualLearner, LearnerConfig, instantaneous_regret


# {
#   "責務": {"evaluate": "学習した方策の強さを測る"},
#   "処理": ["全局面の最善手一致率", "ランダム相手と完全な相手への得点率（両席・貪欲）"],
#   "引数": {"learner": "学習済みの学習器", "games": "席ごとの対局数", "seed": "乱数の種"},
#   "戻り値": {"metrics": "辞書"}
# }
def evaluate(learner: CounterfactualLearner, games: int, seed: int) -> dict:
    def policy(board):
        legal = np.zeros((1, 9), dtype=bool)
        legal[0, ttt.legal_moves(board)] = True
        return learner.policy(ttt.features(board)[None, :], legal)[0]

    return {
        "optimal_accuracy": ttt.optimal_accuracy(learner.policy),
        "score_vs_random": ttt.play_match(policy, ttt.uniform_policy, games, seed),
        "score_vs_perfect": ttt.play_match(policy, ttt.perfect_policy, games, seed),
    }


# {
#   "責務": {"evaluate_behavior": "標本を作った行動方策（ε の確率でランダム、それ以外は最善手）の強さを測る。学習前の基準"},
#   "処理": ["最善手一致率は、確率の最大の手（最善手の先頭）で測る", "対局は確率に従って標本する"],
#   "引数": {"epsilon": "乱択の確率", "games": "席ごとの対局数", "seed": "乱数の種"},
#   "戻り値": {"metrics": "辞書"}
# }
def evaluate_behavior(epsilon: float, games: int, seed: int) -> dict:
    def policy(board):
        return (1 - epsilon) * ttt.perfect_policy(board) + epsilon * ttt.uniform_policy(board)

    def batch(x, legal):
        return np.stack([policy(ttt.board_from_features(row)) for row in x])

    return {
        "optimal_accuracy": ttt.optimal_accuracy(batch),
        "score_vs_random": ttt.play_match(policy, ttt.uniform_policy, games, seed, greedy=False),
        "score_vs_perfect": ttt.play_match(policy, ttt.perfect_policy, games, seed, greedy=False),
    }


# {
#   "責務": {"main": "引数を読み、モード別・再解析の実験を seed ごとに走らせて集計する"},
#   "処理": ["行動方策だけの強さ（学習前の基準）を測る", "モードごとに学習して測る", "再解析の優先とランダムを比べる"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "0"},
#   "副作用": {"ファイルシステム": "結果 JSON を書く"}
# }
def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--seeds", type=int, default=5)
    parser.add_argument("--games", type=int, default=600)
    parser.add_argument("--epsilon", type=float, default=0.6)
    parser.add_argument("--explore", type=float, default=0.6)
    parser.add_argument("--steps", type=int, default=1500)
    parser.add_argument("--device", default="auto", choices=["auto", "cpu", "gpu"])
    args = parser.parse_args(argv)
    device_mod, budget_mod, _ = load_learning_core()
    budget_mod.apply_budget(budget_mod.ResourceBudget(1, 3072, args.out.parent / "work"))
    device = device_mod.resolve_device(args.device)
    modes = ["imitation", "outcome_imitation", "regret_policy", "q_regression"]
    results: dict = {"device": device.describe(), "args": {k: str(v) for k, v in vars(args).items()}, "runs": []}
    results["behavior_policy"] = evaluate_behavior(args.epsilon, 200, 0)
    for seed in range(args.seeds):
        ds = ttt.generate_dataset(args.games, args.epsilon, args.explore, 0.3, 0.3, seed=100 + seed)
        row: dict = {"seed": seed, "rows": len(ds)}
        for mode in modes + ["regret_policy+priority"]:
            cfg = LearnerConfig(mode=mode.split("+")[0], steps=args.steps, prioritize=mode.endswith("priority"), seed=seed)
            learner = CounterfactualLearner(cfg, device)
            row[mode] = {"loss": learner.fit(ds), **evaluate(learner, 200, seed)}
        # 再解析: 全評価が雑音付きの浅い評価のデータで、後悔の大きい上位 20% を厳密値へ置換する（優先）か、同数をランダムに置換する
        noisy = ttt.generate_dataset(args.games, args.epsilon, args.explore, 1.0, 0.5, seed=200 + seed)
        regret = instantaneous_regret(noisy)
        score = np.nan_to_num(np.nanmax(np.where(np.isnan(regret), -1.0, regret), axis=1), nan=0.0)
        k = int(0.2 * len(noisy))
        for name, rows in (
            ("reanalysis_none", np.array([], dtype=int)),
            ("reanalysis_priority", np.argsort(-score)[:k]),
            ("reanalysis_random", np.random.default_rng(seed).choice(len(noisy), size=k, replace=False)),
        ):
            copy = ttt.generate_dataset(args.games, args.epsilon, args.explore, 1.0, 0.5, seed=200 + seed)
            ttt.reanalyze_rows(copy, rows)
            learner = CounterfactualLearner(LearnerConfig(mode="regret_policy", steps=args.steps, seed=seed), device)
            row[name] = {"loss": learner.fit(copy), **evaluate(learner, 200, seed)}
        results["runs"].append(row)
    keys = [k for k in results["runs"][0] if isinstance(results["runs"][0][k], dict)]
    summary = {}
    for k in keys:
        summary[k] = {
            m: [float(np.mean([r[k][m] for r in results["runs"]])), float(np.std([r[k][m] for r in results["runs"]]))]
            for m in ("optimal_accuracy", "score_vs_random", "score_vs_perfect")
        }
    results["summary_mean_std"] = summary
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(results, indent=1), encoding="utf-8")
    for k, v in summary.items():
        print(k, {m: f"{a:.3f}±{b:.3f}" for m, (a, b) in v.items()})
    return 0


if __name__ == "__main__":
    sys.exit(main())
