"""Deep CFR の実行口。game tree の JSON から学習し、搾取可能性の履歴を JSON で出す。

例: python -m namida_learn.run_deep_cfr --tree kuhn.json --iterations 100 --traversals 200 --out result.json
資源は learning_core の ResourceBudget（既定: 1 スレッド・3072 MiB）で適用する。
"""

from __future__ import annotations

import argparse
import json
import math
import resource
import subprocess
import sys
from pathlib import Path
from typing import List, Optional

from .core import load_learning_core
from .deep_cfr import DeepCfr, DeepCfrConfig
from .game_tree import exploitability, load_tree, write_profile


# {
#   "責務": {"external_check": "C++ の game_tool eval で戦略の搾取可能性を独立に測る"},
#   "処理": ["戦略ファイルを書く", "game_tool eval を実行して JSON を読む"],
#   "引数": {"tool": "namida_golem_game_tool のパス", "game": "ゲーム名（game_tool の名前）", "tree": "game tree", "profile": "戦略の組", "work": "作業 dir"},
#   "戻り値": {"result": "game_tool の出力の辞書"},
#   "副作用": {"ファイルシステム": "戦略ファイルを書く"}
# }
def external_check(tool: str, game: str, tree, profile, work: Path) -> dict:
    path = work / "profile.tsv"
    write_profile(tree, profile, path)
    out = subprocess.run([tool, "eval", game, str(path)], capture_output=True, text=True, check=True)
    return json.loads(out.stdout)


# {
#   "責務": {"select_discount": "学習するゲーム自身で C++ の割引指数の自動選択（game_tool select）を行い、選択の記録を読む"},
#   "処理": ["game_tool select を実行する", "標準出力の JSON を読む"],
#   "引数": {"tool": "namida_golem_game_tool のパス", "game": "ゲーム名", "budget": "候補ごとのノード訪問数"},
#   "戻り値": {"selection": "game・budget・chosen・trials を持つ辞書（discount_selection_json）"},
#   "エラー": {"CalledProcessError": "game_tool が失敗した時"}
# }
def select_discount(tool: str, game: str, budget: int) -> dict:
    out = subprocess.run([tool, "select", game, str(budget)], capture_output=True, text=True, check=True)
    return json.loads(out.stdout)


# {
#   "責務": {"weight_powers": "自動選択の割引指数から、後悔と戦略の標本の重みの指数（alpha, gamma）を決める"},
#   "処理": ["mode が linear、または選択が無ければ (1, 1)", "選択があれば chosen の alpha と gamma を返す"],
#   "引数": {"selection": "discount_selection_json の辞書（無ければ None）", "mode": "selected か linear"},
#   "戻り値": {"powers": "(alpha, gamma) の組"},
#   "エラー": {"ValueError": "mode が未知、または選択の alpha・gamma が有限の正でない"}
# }
def weight_powers(selection: Optional[dict], mode: str) -> tuple:
    if mode == "linear" or selection is None:
        return 1.0, 1.0
    if mode != "selected":
        raise ValueError(f"未知の重みの mode です: {mode}")
    chosen = selection["chosen"]
    alpha, gamma = float(chosen["alpha"]), float(chosen["gamma"])
    if not (math.isfinite(alpha) and alpha > 0 and math.isfinite(gamma) and gamma > 0):
        raise ValueError("選択された alpha・gamma が有限の正ではありません")
    return alpha, gamma


# {
#   "責務": {"main": "引数を読み、資源を適用して Deep CFR を学習し、結果を JSON で書く"},
#   "処理": ["資源の上限を適用する", "デバイスを選ぶ", "学習する", "最終の平均戦略を C++ で照合する（指定時）", "結果を書く"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "0"},
#   "副作用": {"ファイルシステム": "結果 JSON と checkpoint を書く"}
# }
def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tree", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--iterations", type=int, default=30)
    parser.add_argument("--traversals", type=int, default=200)
    parser.add_argument("--evaluate-every", type=int, default=10)
    parser.add_argument("--regret-steps", type=int, default=100)
    parser.add_argument("--strategy-steps", type=int, default=1500)
    parser.add_argument("--reinit", action="store_true")
    parser.add_argument("--table-baseline", action="store_true", help="ネットの代わりに標本の重み付き平均の表を使う（誤差の切り分け用）")
    parser.add_argument("--lr", type=float, default=2e-3)
    parser.add_argument("--width", type=int, default=32)
    parser.add_argument("--depth", type=int, default=2)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--device", default="auto", choices=["auto", "cpu", "gpu"])
    parser.add_argument("--threads", type=int, default=1)
    parser.add_argument("--memory-mb", type=int, default=3072)
    parser.add_argument("--checkpoint-dir", type=Path)
    parser.add_argument("--resume", action="store_true")
    parser.add_argument("--game-tool")
    parser.add_argument("--game-name")
    parser.add_argument("--select-budget", type=int, default=20000, help="割引指数の自動選択で候補ごとに使うノード訪問数（Issue #309）")
    parser.add_argument("--weight", default="selected", choices=["selected", "linear"], help="標本の重み: selected は自動選択の alpha・gamma を t^alpha・t^gamma に写す。linear は線形（t）。比較用（#309）")
    args = parser.parse_args(argv)

    device_mod, budget_mod, _models = load_learning_core()
    budget = budget_mod.ResourceBudget(args.threads, args.memory_mb, args.out.parent / "work")
    budget_mod.apply_budget(budget)
    device = device_mod.resolve_device(args.device)
    tree = load_tree(args.tree)
    # 学習の前に、この学習のゲーム自身で割引指数を自己計測で選ぶ。固定値を決定に使わない。
    selection = select_discount(args.game_tool, args.game_name, args.select_budget) if args.game_tool and args.game_name else None
    # 標本の重みに自動選択の割引指数を写す（#309）。選択が無い時、または linear 指定の時は線形 CFR（1）。
    weight_alpha, weight_gamma = weight_powers(selection, args.weight)
    config = DeepCfrConfig(
        iterations=args.iterations, traversals=args.traversals, regret_steps=args.regret_steps,
        strategy_steps=args.strategy_steps, reinit=args.reinit, seed=args.seed, table_baseline=args.table_baseline,
        lr=args.lr, width=args.width, depth=args.depth, alpha=weight_alpha, gamma=weight_gamma,
    )
    learner = DeepCfr(tree, config, device)
    if args.resume and args.checkpoint_dir is not None:
        learner.load(args.checkpoint_dir)
    history = learner.train(args.iterations, args.evaluate_every)
    if args.checkpoint_dir is not None:
        learner.save(args.checkpoint_dir)
    result = {
        "game": tree.name, "fingerprint": tree.fingerprint, "device": device.describe(),
        "budget": budget.to_dict(), "config": config.__dict__,
        "history": history, "peak_rss_mb": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1024,
        "state_digest": learner.state_digest(), "discount_selection": selection,
    }
    if args.game_tool and args.game_name:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        profile = learner.average_profile()
        result["external_check"] = external_check(args.game_tool, args.game_name, tree, profile, args.out.parent)
        result["python_exploitability"] = exploitability(tree, profile)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=1), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
