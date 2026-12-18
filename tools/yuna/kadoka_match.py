"""ユナのチャンピオンを Kadoka 探索（kadoka_usi_engine）と対局させ、同じ式でゲートを判定する（Issue #316）。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))

from privileged_distill.leakage import LeakageResult  # noqa: E402
from yuna.gate import same_deploy_compute_gate  # noqa: E402
from yuna.match_gate import read_games  # noqa: E402

ENGINE = HERE / "usi_engine.py"
USI_MATCH = HERE.parent / "usi_match" / "usi_match.py"
NAME_YUNA = "yuna-champion"
NAME_KADOKA = "kadoka-usi-nodes"


# {
#   "責務": {"kadoka_match_config": "ユナ（生徒）と Kadoka 探索の対局の usi_match 設定を作る（先後交互・ランダム合法手の開始局面）"},
#   "処理": [
#     "ユナは usi_engine.py の温度付き選択で、Kadoka は kadoka_usi_engine で指す",
#     "両者とも go nodes 1 にして、1 手あたりの計算量を揃える",
#     "開始局面は random_legal（局ごとに seed と番号で変わる）にする"
#   ],
#   "引数": {"bundle": "ユナのモデル", "kadoka_engine": "kadoka_usi_engine のパス", "games": "局数（偶数）", "max_plies": "手数上限", "seed": "乱数の種", "temperature": "ユナの温度"},
#   "戻り値": {"config": "usi_match の設定"}
# }
def kadoka_match_config(bundle: Path, kadoka_engine: str, games: int, max_plies: int, seed: int, temperature: float) -> Dict[str, Any]:
    return {
        "engines": {
            "a": {"name": NAME_YUNA, "command": sys.executable, "args": [str(ENGINE), "--model", str(bundle), "--temperature", str(temperature), "--seed", str(seed)]},
            "b": {"name": NAME_KADOKA, "command": kadoka_engine, "args": []},
        },
        "match": {
            "games": games,
            "seed": seed,
            "max_plies": max_plies,
            "opening_plies": 8,
            "opening_mode": "random_legal",
            "jobs": 4,
            "pass_threshold": 0.5,
            "go": {"nodes": 1},
        },
    }


# {
#   "責務": {"run_kadoka_match": "ユナと Kadoka 探索の対局を usi_match で行い、同じ式でゲートを判定する"},
#   "処理": ["設定を out/config.json に書き、usi_match を子プロセスで実行する", "games.jsonl から勝敗と手数上限の数を数える", "gate_from_match で下限を求める（判定式は gate.py と match_gate.py の既存の式）"],
#   "引数": {"bundle": "ユナのモデル", "kadoka_engine": "kadoka_usi_engine のパス", "out_dir": "出力先", "games": "局数", "max_plies": "手数上限", "seed": "乱数の種", "temperature": "温度", "deploy_units": "ユナのパラメータ数", "baseline_units": "比較の基準の計算量"},
#   "戻り値": {"result": "W/L/D・手数上限到達・開始局面の数・判定"},
#   "エラー": {"RuntimeError": "usi_match が失敗した"}
# }
def run_kadoka_match(bundle: Path, kadoka_engine: str, out_dir: Path, games: int, max_plies: int, seed: int, temperature: float, deploy_units: float, baseline_units: float) -> Dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    cfg = kadoka_match_config(bundle, kadoka_engine, games, max_plies, seed, temperature)
    cfg_path = out_dir / "config.json"
    cfg_path.write_text(json.dumps(cfg, ensure_ascii=False, indent=2), encoding="utf-8")
    proc = subprocess.run(
        [sys.executable, str(USI_MATCH), "--config", str(cfg_path), "--out", str(out_dir / "out")],
        capture_output=True,
        text=True,
    )
    if proc.returncode not in (0, 3):
        raise RuntimeError(f"usi_match が失敗しました: {proc.returncode}\n{proc.stderr[-2000:]}")
    games_path = out_dir / "out" / "games.jsonl"
    rows = read_games(games_path)
    # a がユナ（先後は交互）。a_win はユナの勝ち、b_win は Kadoka の勝ち
    wins = sum(1 for r in rows if r["result"] == "a_win")
    losses = sum(1 for r in rows if r["result"] == "b_win")
    draws = sum(1 for r in rows if r["result"] == "draw")
    max_hit = sum(1 for r in rows if r.get("reason") == "max_plies")
    openings = {str(r["opening"]): r["opening_moves"] for r in rows}
    # 判定式は gate.py の同じ式（引分を半勝、試行 2N・成功 2W+D）。漏洩検査は学習の行で別に行う
    leakage = [LeakageResult("kadoka_match", True, "対局の判定では漏洩検査は学習の行で行う")]
    gate = same_deploy_compute_gate(2 * wins + draws, 2 * len(rows), deploy_units, baseline_units, leakage)
    result = {
        "games": len(rows),
        "W_L_D": [wins, losses, draws],
        "max_plies_reached": max_hit,
        "openings_distinct": len({tuple(v) for v in openings.values()}),
        "gate_lower_bound": gate.lower_bound,
        "gate_win_rate": gate.win_rate,
        "gate_threshold": 0.5,
        "passed": bool(gate.lower_bound > 0.5 and gate.deploy_units <= gate.baseline_units),
        "seed": seed,
        "max_plies": max_plies,
        "temperature": temperature,
    }
    (out_dir / "kadoka_match_result.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


# {
#   "責務": {"main": "引数のユナのモデルを Kadoka 探索と対局させ、結果を表示する"},
#   "処理": ["引数を読み、run_kadoka_match を呼ぶ", "結果を JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="ユナと Kadoka 探索の対局（Issue #316）")
    parser.add_argument("--bundle", required=True)
    parser.add_argument("--kadoka-engine", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--games", type=int, default=40)
    parser.add_argument("--max-plies", type=int, default=320)
    parser.add_argument("--seed", type=int, default=316)
    parser.add_argument("--temperature", type=float, default=1.0)
    parser.add_argument("--deploy-units", type=float, required=True)
    parser.add_argument("--baseline-units", type=float, required=True)
    args = parser.parse_args(argv)
    result = run_kadoka_match(
        Path(args.bundle), args.kadoka_engine, Path(args.out), args.games, args.max_plies,
        args.seed, args.temperature, args.deploy_units, args.baseline_units,
    )
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
