"""Doorsへようこそ（#320）の強さの実験: ランダム方策の初期データ、Expert Iteration、最終の対局評価、引き分けの原因の計測。

閾値は実行前に決め、このファイルの定数として記録する（結果を見てから変えない）。
GPU は自動判定し、無ければ CPU（結果に gpu_checked と device を記録する）。
実行: python3 -m doors_ai.experiment --tool <kadoka_doors_tool> --usi <USI エンジン> --work <dir>
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any, Dict, List

from doors_ai.core import DoorsTool, load_model, selfplay_records
from doors_ai.ei import run_expert_iteration
from doors_ai.play import direct_player, match, random_player, search_player, value_only_player, usi_player
from doors_ai.train import build_dataset, train_run
from doors_ai.usi_player import UsiEngine

# 事前登録の閾値（得点率。勝ち 1、引き分け 0.5）。#320 の初期値
THRESHOLD_VS_RANDOM = 0.8
THRESHOLD_VS_PREVIOUS = 0.55
THRESHOLD_VS_USI_REFERENCE = 0.5


# {
#   "責務": {"judge": "得点率を事前登録の閾値と比べ、合否を返す"},
#   "処理": ["得点率が閾値以上なら合格とする"],
#   "引数": {"score": "得点率", "threshold": "事前登録の閾値"},
#   "戻り値": {"passed": "合格なら真"},
#   "副作用": "なし"
# }
def judge(score: float, threshold: float) -> bool:
    return score >= threshold


# {
#   "責務": {"cap_study": "ランダム方策どうしの対局で、最大手数ごとの詰みで終わる割合を測る（引き分けの原因の切り分け）"},
#   "処理": ["最大手数の候補ごとに、ランダム同士の対局を行う", "詰みで終わった数と平均手数を返す"],
#   "引数": {"tool": "DoorsTool", "caps": "最大手数の一覧", "games": "各条件の局数", "seed": "乱数 seed"},
#   "戻り値": {"rows": "最大手数ごとの詰み数・上限数・平均手数"},
#   "副作用": "なし"
# }
def cap_study(tool: DoorsTool, caps: List[int], games: int, seed: int) -> List[Dict[str, Any]]:
    rows = []
    for cap in caps:
        summary = match(tool, random_player(), random_player(), games, seed, cap)
        rows.append(
            {
                "max_plies": cap,
                "games": games,
                "mate_ends": summary["mate_ends"],
                "cap_ends": summary["cap_ends"],
                "mean_plies": summary["mean_plies"],
            }
        )
    return rows


# {
#   "責務": {"run_experiment": "初期データ→学習→Expert Iteration→最終の対局評価→引き分けの切り分けを行い、結果を JSON で残す"},
#   "処理": [
#     "ランダム方策の自己対局で初期データを作り、学習する（第 0 世代）",
#     "Expert Iteration を回す（採否は GATE_THRESHOLD）",
#     "最良の構成を、ランダム・第 0 世代・価値のみの評価器・外部 USI エンジンと対局させ、事前登録の閾値で判定する",
#     "最大手数ごとの詰みの割合を測る"
#   ],
#   "引数": {
#     "tool": "DoorsTool", "usi_command": "外部 USI エンジンの起動コマンド", "work": "作業ディレクトリ",
#     "kind": "モデルの種類", "size": "大きさ", "gen0_games": "初期データの局数", "max_plies": "最大手数",
#     "epochs": "エポック数", "generations": "Expert Iteration の世代数", "selfplay_games": "各世代の自己対局数",
#     "budget": "固定予算", "gate_games": "採否の対局数", "final_games": "最終評価の局数", "seed": "乱数 seed", "device": "auto / cpu / gpu"
#   },
#   "戻り値": {"result": "experiment.json の内容（辞書）"},
#   "副作用": {"ファイルシステム": "作業ディレクトリへ書く"},
#   "エラー": {"RuntimeError": "自己対局の生成や USI エンジンの起動に失敗した"}
# }
def run_experiment(
    tool: str,
    usi_command: List[str],
    work: Path,
    kind: str,
    size: str,
    gen0_games: int,
    max_plies: int,
    epochs: int,
    generations: int,
    selfplay_games: int,
    budget: int,
    gate_games: int,
    final_games: int,
    seed: int,
    device: str,
) -> Dict[str, Any]:
    work = Path(work)
    work.mkdir(parents=True, exist_ok=True)

    records = selfplay_records(tool, gen0_games, seed, max_plies)
    dataset = build_dataset(records, work / "gen0" / "data")
    gen0_run = train_run(kind, size, work / "gen0" / "data", work / "gen0" / "run", epochs, seed, device)

    proc = DoorsTool(tool)
    engine = UsiEngine(usi_command, nodes=1)
    try:
        history, best_run = run_expert_iteration(
            proc,
            work / "ei",
            work / "gen0" / "run",
            generations,
            selfplay_games,
            budget,
            max_plies,
            gate_games,
            kind,
            size,
            epochs,
            seed + 10,
            device,
        )
        best = load_model(best_run, device=device)
        gen0 = load_model(work / "gen0" / "run", device=device)

        final: Dict[str, Any] = {}
        final["best_search_vs_random"] = match(
            proc, search_player(best, budget), random_player(), final_games, seed + 1, max_plies
        )
        final["best_search_vs_random"]["threshold"] = THRESHOLD_VS_RANDOM
        final["best_search_vs_random"]["passed"] = judge(final["best_search_vs_random"]["score"], THRESHOLD_VS_RANDOM)

        final["best_direct_vs_random"] = match(proc, direct_player(best), random_player(), final_games, seed + 2, max_plies)
        final["best_value_only_vs_random"] = match(
            proc, value_only_player(best), random_player(), final_games, seed + 3, max_plies
        )
        final["best_search_vs_gen0_search"] = match(
            proc, search_player(best, budget), search_player(gen0, budget), final_games, seed + 4, max_plies
        )
        final["best_search_vs_gen0_search"]["threshold"] = THRESHOLD_VS_PREVIOUS
        final["best_search_vs_gen0_search"]["passed"] = judge(
            final["best_search_vs_gen0_search"]["score"], THRESHOLD_VS_PREVIOUS
        )
        final["best_search_vs_usi_reference"] = match(
            proc, search_player(best, budget), usi_player(engine, "usi_reference"), final_games, seed + 5, max_plies
        )
        final["best_search_vs_usi_reference"]["threshold"] = THRESHOLD_VS_USI_REFERENCE
        final["best_search_vs_usi_reference"]["passed"] = judge(
            final["best_search_vs_usi_reference"]["score"], THRESHOLD_VS_USI_REFERENCE
        )

        cap = cap_study(proc, [100, 200, 400], 20, seed + 6)
        long_game = match(proc, search_player(best, budget), random_player(), final_games, seed + 7, 400)
    finally:
        engine.close()
        proc.close()

    result = {
        "issue": 320,
        "architecture": {"kind": kind, "size": size},
        "pre_registered": {
            "tau": 0.5,
            "gate_threshold_vs_previous": THRESHOLD_VS_PREVIOUS,
            "threshold_vs_random": THRESHOLD_VS_RANDOM,
            "threshold_vs_usi_reference": THRESHOLD_VS_USI_REFERENCE,
            "max_plies": max_plies,
            "budget": budget,
            "note": "#320 の初期値。結果を見てから変えない",
        },
        "gen0": {"dataset": dataset, "run": gen0_run},
        "expert_iteration": history,
        "best_run": str(best_run),
        "final": final,
        "cap_study_random_vs_random": cap,
        "long_game_search_vs_random_cap400": long_game,
        "usi_reference": "kadoka_usi_engine（既存の USI エンジン。#319 の不気味な種は未実装のための代替）",
    }
    (work / "experiment.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


# {
#   "責務": {"main": "実験の CLI 入口"},
#   "処理": ["引数を読む", "run_experiment を呼ぶ", "合否の要約を標準出力へ出す"],
#   "引数": {"argv": "引数列。None なら sys.argv"},
#   "戻り値": {"exit_code": "成功は 0"},
#   "副作用": {"ファイルシステム": "作業ディレクトリへ書く"}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Doorsへようこそ（#320）の強さの実験")
    parser.add_argument("--tool", required=True)
    parser.add_argument("--usi", required=True, help="USI エンジンの実行ファイル")
    parser.add_argument("--work", required=True)
    parser.add_argument("--kind", default="transformer")
    parser.add_argument("--size", default="tiny")
    parser.add_argument("--gen0-games", type=int, default=40)
    parser.add_argument("--max-plies", type=int, default=200)
    parser.add_argument("--epochs", type=int, default=3)
    parser.add_argument("--generations", type=int, default=3)
    parser.add_argument("--selfplay-games", type=int, default=30)
    parser.add_argument("--budget", type=int, default=8)
    parser.add_argument("--gate-games", type=int, default=10)
    parser.add_argument("--final-games", type=int, default=20)
    parser.add_argument("--seed", type=int, default=320)
    parser.add_argument("--device", default="auto")
    args = parser.parse_args(argv)
    result = run_experiment(
        args.tool, [args.usi], Path(args.work), args.kind, args.size, args.gen0_games, args.max_plies,
        args.epochs, args.generations, args.selfplay_games, args.budget, args.gate_games, args.final_games,
        args.seed, args.device,
    )
    summary = {k: {"score": v["score"], "passed": v.get("passed")} for k, v in result["final"].items()}
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
