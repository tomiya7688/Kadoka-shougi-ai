#!/usr/bin/env python3
"""雪の村の死神ユキムラの昇格判定を、既存の採用判定（tools/league_learning/adoption_gate.py）へ接続する CLI（Issue #305 完了条件「対局結果による昇格判定の接続」）。"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import adoption_gate  # noqa: E402
from yuki_manifest import ManifestError, load_manifest  # noqa: E402

EXIT_INVALID = 3


# {
#   "責務": {"build_gate_argv": "ユキムラの判定の引数を、採用判定 CLI の引数列へ組み直す"},
#   "処理": ["必須の指標・閾値・局数・対局フォルダを並べる", "危険判定ファイルが指定された時だけ追加する"],
#   "引数": {"args": "parse_args の結果（閾値は利用者が指定した値のまま。既定値は作らない）"},
#   "戻り値": {"argv": "adoption_gate.main へ渡す引数の一覧"}
# }
def build_gate_argv(args: argparse.Namespace) -> list[str]:
    argv = [
        "--before", str(args.before),
        "--after", str(args.after),
        "--metric", args.metric,
        "--min-gain", args.min_gain,
        "--min-games", args.min_games,
    ]
    if args.danger_flags_before is not None:
        argv += ["--danger-flags-before", str(args.danger_flags_before)]
    if args.danger_flags_after is not None:
        argv += ["--danger-flags-after", str(args.danger_flags_after)]
    return argv


# {
#   "責務": {"main": "manifest を検査してから、ユキムラの学習前後の昇格判定を行う CLI を実行する"},
#   "処理": ["引数を読む", "manifest が ユキムラの有効な manifest か検査する", "build_gate_argv の引数で adoption_gate.main を呼ぶ"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "採用は 0、戻しは 1、判定不能は 2（adoption_gate と同じ）。manifest の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの昇格判定（対局の summary と games の比較）")
    parser.add_argument("--manifest", required=True, type=Path, help="ユキムラの公式 AI manifest")
    parser.add_argument("--before", required=True, type=Path, metavar="summary.json", help="学習前の summary.json")
    parser.add_argument("--after", required=True, type=Path, metavar="summary.json", help="学習後の summary.json")
    parser.add_argument("--metric", required=True, choices=adoption_gate.METRICS, help="判定に使う指標（既定値はありません）")
    parser.add_argument("--min-gain", required=True, help="採用に必要な改善量の下限（閾値は #305 の実測後に定める）")
    parser.add_argument("--min-games", required=True, help="before と after の両方に必要な最少局数")
    parser.add_argument("--danger-flags-before", type=Path, default=None, help="学習前の危険判定ファイル（dangerous_move_rate のとき必須）")
    parser.add_argument("--danger-flags-after", type=Path, default=None, help="学習後の危険判定ファイル（dangerous_move_rate のとき必須）")
    args = parser.parse_args(argv)
    try:
        load_manifest(args.manifest)
    except ManifestError as error:
        for problem in error.problems:
            print(f"エラー: {problem}", file=sys.stderr)
        return EXIT_INVALID
    except OSError as error:
        print(f"エラー: manifest を読めません: {error}", file=sys.stderr)
        return EXIT_INVALID
    return adoption_gate.main(build_gate_argv(args))


if __name__ == "__main__":
    sys.exit(main())
