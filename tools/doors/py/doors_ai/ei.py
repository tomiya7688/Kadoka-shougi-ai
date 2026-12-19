"""Expert Iteration（#320 の学習）: モデル方策の自己対局で探索分布を作り、それを目標に学び直し、前の世代と対局して採否を決める。

方策の目標は「固定予算の探索で評価した手の softmax（温度 TAU）」（search target distillation）。
価値の目標は自己対局の勝敗。採否は、新しい世代が前の最良に対して GATE_THRESHOLD 以上の得点率を取った時だけ。
閾値と温度は実行前に決めた #320 の初期値で、結果を見てから変えない。
"""

from __future__ import annotations

import json
import math
import random
from pathlib import Path
from typing import Any, Dict, List, Tuple

from doors_ai.benchmark import validation_metrics
from doors_ai.core import DoorsTool, ModelHandle, fixed_budget_scores, load_model, selfplay_records
from doors_ai.play import START_SFEN, match, search_player
from doors_ai.train import build_dataset, train_run

# 探索分布の温度（小さいほど最善手に寄る）。#320 の初期値、事前登録
TAU = 0.5
# 採否の得点率の閾値（前の最良に対して）。#320 の初期値、事前登録
GATE_THRESHOLD = 0.55
# 学習に使う直近の行数（リプレイの窓）。#320 の初期値
REPLAY_WINDOW_ROWS = 6000


# {
#   "責務": {"model_selfplay": "モデル方策で自己対局し、探索分布つきの学習レコードを作る"},
#   "処理": [
#     "各局面を符号化し、固定予算の探索で手の評価値を得る",
#     "評価値の softmax（温度 TAU）を目標 pi とし、その分布から手を 1 つ選んで進める",
#     "終局後、勝敗を各局面の手番側の視点の z にする（手数上限は 0）"
#   ],
#   "引数": {
#     "tool": "DoorsTool", "handle": "ModelHandle（自己対局に使う最良の世代）", "games": "対局数",
#     "budget": "固定予算（評価する子局面の数。#320 の初期値）", "max_plies": "最大手数", "seed": "乱数 seed"
#   },
#   "戻り値": {"records": "局面レコードの列（board・hand・side・pi・z）", "stats": "対局数・詰みで終わった数・平均手数"},
#   "副作用": "なし"
# }
def model_selfplay(
    tool: DoorsTool, handle: ModelHandle, games: int, budget: int, max_plies: int, seed: int
) -> Tuple[List[Dict[str, Any]], Dict[str, float]]:
    rng = random.Random(seed)
    records: List[Dict[str, Any]] = []
    mate_ends = 0
    lengths: List[int] = []
    for _ in range(games):
        sfen = START_SFEN
        rows: List[Dict[str, Any]] = []
        winner = None
        plies = 0
        for _ply in range(max_plies):
            record = tool.encode(sfen)
            side = int(record["side"])
            if record["terminal"] or not record["legal"]:
                winner = 1 - side
                mate_ends += 1
                break
            values, _nodes = fixed_budget_scores(handle, record, budget)
            indices = sorted(values)
            top = max(values.values())
            weights = [math.exp((values[i] - top) / TAU) for i in indices]
            total = sum(weights)
            rows.append(
                {
                    "board": record["board"],
                    "hand": record["hand"],
                    "side": side,
                    "pi": [[i, w / total] for i, w in zip(indices, weights)],
                }
            )
            choice = rng.choices(indices, weights=weights, k=1)[0]
            child = next(c for c in record["children"] if c["index"] == choice)
            sfen = child["sfen"]
            plies += 1
        for row in rows:
            row["z"] = 0 if winner is None else (1 if row["side"] == winner else -1)
        records.extend(rows)
        lengths.append(plies)
    stats = {
        "games": games,
        "mate_ends": mate_ends,
        "cap_ends": games - mate_ends,
        "mean_plies": (sum(lengths) / len(lengths)) if lengths else 0.0,
        "rows": len(records),
    }
    return records, stats


# {
#   "責務": {"run_expert_iteration": "Expert Iteration を指定の世代数だけ回し、各世代の採否と測定値を返す"},
#   "処理": [
#     "最良の世代で自己対局し、直近の窓を学習レコードにする",
#     "学習（学習基盤）し、新しい世代を作る",
#     "新旧の固定予算探索を対局させ、閾値以上なら新しい世代を最良にする",
#     "世代ごとの記録を返す（検証損失・自己対局の統計・得点率・採否）"
#   ],
#   "引数": {
#     "tool": "DoorsTool", "work": "作業ディレクトリ", "start_run": "最初の最良の学習結果ディレクトリ",
#     "generations": "回す世代数", "games": "各世代の自己対局数", "budget": "固定予算", "max_plies": "最大手数",
#     "gate_games": "採否の対局数", "kind": "モデルの種類", "size": "大きさ", "epochs": "各世代のエポック数",
#     "seed": "乱数 seed", "device": "auto / cpu / gpu"
#   },
#   "戻り値": {"history": "世代ごとの記録の一覧", "best_run": "最終的な最良の学習結果ディレクトリ"},
#   "副作用": {"ファイルシステム": "gen 別のデータと学習結果、historical_ei.json を書く"}
# }
def run_expert_iteration(
    tool: DoorsTool,
    work: Path,
    start_run: Path,
    generations: int,
    games: int,
    budget: int,
    max_plies: int,
    gate_games: int,
    kind: str,
    size: str,
    epochs: int,
    seed: int,
    device: str = "auto",
) -> Tuple[List[Dict[str, Any]], Path]:
    work = Path(work)
    best_run = Path(start_run)
    buffer: List[Dict[str, Any]] = []
    history: List[Dict[str, Any]] = []
    for generation in range(1, generations + 1):
        best_handle = load_model(best_run, device=device)
        records, stats = model_selfplay(tool, best_handle, games, budget, max_plies, seed + generation)
        buffer = (buffer + records)[-REPLAY_WINDOW_ROWS:]

        gen_dir = work / f"gen{generation}"
        dataset = build_dataset(buffer, gen_dir / "data")
        run_dir = gen_dir / "run"
        run = train_run(kind, size, gen_dir / "data", run_dir, epochs, seed + generation, device)
        new_handle = load_model(run_dir, device=device)

        val_rows = dataset["rows_val"]
        metrics = validation_metrics(new_handle, buffer[-val_rows:])

        gate = match(
            tool,
            search_player(new_handle, budget),
            search_player(best_handle, budget),
            gate_games,
            seed + 1000 * generation,
            max_plies,
        )
        passed = gate["score"] >= GATE_THRESHOLD
        if passed:
            best_run = run_dir
        history.append(
            {
                "generation": generation,
                "run": str(run_dir),
                "selfplay": stats,
                "rows_in_window": len(buffer),
                "train_seconds": run["train_seconds"],
                "device": run["device"]["name"],
                "gpu_checked": run["gpu_checked"],
                **metrics,
                "gate_vs_previous_best": gate,
                "gate_threshold": GATE_THRESHOLD,
                "accepted": passed,
                "best_after": str(best_run),
            }
        )
    (work / "historical_ei.json").write_text(json.dumps(history, ensure_ascii=False, indent=2), encoding="utf-8")
    return history, best_run
