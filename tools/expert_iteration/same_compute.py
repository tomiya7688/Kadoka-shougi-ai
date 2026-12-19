#!/usr/bin/env python3
"""同一計算量（同じ go nodes）の対局を usi_match で実行し、Student 探索の合否を出す。Issue #313。

候補エンジンと基準エンジンに、同じノード予算（--nodes）を与える。
対局の集計と Wilson 区間は tools/usi_match/usi_match.py の結果を使う。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
USI_MATCH = REPO_ROOT / "tools" / "usi_match" / "usi_match.py"


# {
#   "責務": "候補と基準の2エンジンに同じ nodes 予算を与える usi_match の設定を作る",
#   "処理": ["1: 両エンジンの定義を作る", "2: go を nodes だけにして予算を揃える", "3: 対局数と閾値を入れる"],
#   "引数": {"candidate": "候補エンジンのパス", "baseline": "基準エンジンのパス", "nodes": "ノード予算", "games": "対局数", "threshold": "合格の勝率", "student_file": "候補に読ませる Student の重み（無ければ None）"},
#   "戻り値": "usi_match の設定（dict）"
# }
def make_config(candidate: str, baseline: str, nodes: int, games: int, threshold: float, student_file: str | None = None,
                mix_material: bool = True, scale: int = 1000, seed: int = 1) -> dict:
    cand_options = {"Threads": 1, "USI_Hash": 64}
    if student_file:
        # Student の重みを候補側だけに与える。駒の評価との併用の有無と尺度も候補側だけに与える（Issue #313）
        cand_options["StudentFile"] = student_file
        cand_options["StudentMixMaterial"] = "1" if mix_material else "0"
        cand_options["StudentValueScale"] = str(scale)
    return {
        "engines": {
            "a": {"name": "candidate", "command": candidate, "options": cand_options},
            "b": {"name": "baseline", "command": baseline, "options": {"Threads": 1, "USI_Hash": 64}},
        },
        "match": {
            "games": games,
            "seed": seed,
            "go": {"nodes": nodes},
            "max_plies": 320,
            "opening_plies": 8,
            "jobs": 4,
            "timeout_margin_ms": 5000,
            "pass_threshold": threshold,
        },
    }


# {
#   "責務": "設定を書いて usi_match を実行し、標準出力の集計行を返す",
#   "処理": ["1: 設定を out_dir に書く", "2: usi_match を子プロセスで実行する", "3: 終了コードと集計行を返す"],
#   "引数": {"config": "設定", "out_dir": "出力先"},
#   "戻り値": "(終了コード, 集計行)"
# }
def run_match(config: dict, out_dir: Path):
    out_dir.mkdir(parents=True, exist_ok=True)
    config_path = out_dir / "same_compute_config.json"
    config_path.write_text(json.dumps(config, ensure_ascii=False, indent=2), encoding="utf-8")
    proc = subprocess.run(
        [sys.executable, str(USI_MATCH), "--config", str(config_path), "--out", str(out_dir / "match")],
        capture_output=True, text=True,
    )
    lines = [line for line in proc.stdout.splitlines() if line.startswith("games=")]
    return proc.returncode, (lines[-1] if lines else proc.stderr.strip())


# {
#   "責務": "同一計算量の対局を実行し、合否と集計を表示する",
#   "処理": ["1: 引数を読む", "2: 設定を作って対局を実行する", "3: 集計行を表示する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="同一計算量の対局で Student 探索の合否を出す")
    parser.add_argument("--candidate", required=True, help="候補エンジンの実行ファイル")
    parser.add_argument("--baseline", required=True, help="基準エンジンの実行ファイル")
    parser.add_argument("--nodes", type=int, required=True, help="両者に与える探索ノード数")
    parser.add_argument("--games", type=int, default=100, help="対局数（仮の値 #313）")
    parser.add_argument("--threshold", type=float, default=0.55, help="合格の勝率（仮の値 #313）")
    parser.add_argument("--student", default=None, help="候補に読ませる Student の重み（StudentFile）")
    parser.add_argument("--mix-material", type=int, default=1, help="1 で駒の評価と併用、0 で Student のみ（Issue #313）")
    parser.add_argument("--scale", type=int, default=1000, help="Student の価値の尺度 cp（仮の値 #313）")
    parser.add_argument("--seed", type=int, default=1, help="開始局面の乱数の種（選択に使った種と分ける）")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args(argv)
    config = make_config(args.candidate, args.baseline, args.nodes, args.games, args.threshold, args.student,
                         bool(args.mix_material), args.scale, args.seed)
    code, line = run_match(config, args.out)
    print(f"nodes={args.nodes} {line}")
    return code


if __name__ == "__main__":
    sys.exit(main())
