#!/usr/bin/env python3
"""ユキムラの NNUE のサイズ・構造と探索の速さを合わせて測る（Issue #305 実装フェーズ 9）。

単発の精度（固定局面の誤差・符号一致率）だけで選ばず、NPS・完了深さ・評価の遅延・メモリ・同一時間の対局成績を並べる。
基準（最初の重み）との同一時間の対局で、探索込みの最終的な強さを比べる。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import yuki_bench  # noqa: E402
import yuki_match  # noqa: E402
import yuki_stats  # noqa: E402

EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"JointError": "ベンチマークの入力や実行の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"JointError": "引数の形式が不正、CLI の実行失敗のとき送出される"}
# }
class JointError(Exception):
    pass


# {
#   "責務": {"run_cli": "kadoka_yuki_cli を実行して標準出力の行を返す"},
#   "処理": ["CLI を実行する", "終了コードが 0 でなければ失敗にする"],
#   "引数": {"cli": "kadoka_yuki_cli のパス", "args": "引数"},
#   "戻り値": {"lines": "標準出力の行"},
#   "エラー": {"JointError": "実行に失敗したとき"}
# }
def run_cli(cli: Path, args: list[str]) -> list[str]:
    result = subprocess.run([str(cli), *args], capture_output=True, text=True)
    if result.returncode != 0:
        raise JointError(f"CLI に失敗しました: {result.stderr.strip()}")
    return result.stdout.strip().splitlines()


# {
#   "責務": {"parse_nets": "名前=パス の指定を (名前, パス) の並びにする"},
#   "処理": ["= で分け、名前の重複を検査する"],
#   "引数": {"items": "名前=パス の文字列の並び"},
#   "戻り値": {"nets": "(名前, パス) の並び"},
#   "エラー": {"JointError": "形式の不正、名前の重複、2 件未満のとき"}
# }
def parse_nets(items: list[str]) -> list[tuple[str, Path]]:
    nets: list[tuple[str, Path]] = []
    for item in items:
        name, sep, path = item.partition("=")
        if not sep or not name or not path:
            raise JointError(f"--net は 名前=パス です: {item}")
        if any(name == existing for existing, _ in nets):
            raise JointError(f"名前が重複しています: {name}")
        nets.append((name, Path(path)))
    if len(nets) < 2:
        raise JointError("--net は 2 件以上（最初が基準）必要です")
    return nets


# {
#   "責務": {"main": "各重みの単発精度・速さ・同一時間の対局成績を測って JSON で出す"},
#   "処理": ["固定局面で精度を測る", "探索ベンチで NPS・完了深さ・遅延を測る", "評価の速さを測る", "基準との同一時間の対局を行う"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="NNUE のサイズ・構造と探索速度の合同ベンチマーク")
    parser.add_argument("--cli", required=True, type=Path)
    parser.add_argument("--net", action="append", required=True, help="名前=重みのパス（最初が基準）")
    parser.add_argument("--fixed", required=True, type=Path, help="固定局面（yuki_features.py fixed の出力）")
    parser.add_argument("--feature-count", required=True, type=int)
    parser.add_argument("--min-abs", required=True, type=int)
    parser.add_argument("--movetime-ms", required=True, type=int, help="探索ベンチの 1 手の時間")
    parser.add_argument("--nodes", required=True, type=int, help="対局の 1 手のノード数（同一 compute。NPS は別に報告する）")
    parser.add_argument("--games", type=int, default=400, help="基準との総局数（jobs x 2 の倍数。判定は 95% 信頼区間）")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--max-plies", required=True, type=int)
    parser.add_argument("--out", required=True, type=Path, help="報告の出力先（既存ファイルは上書きしません）")
    args = parser.parse_args(argv)
    try:
        if args.out.exists():
            raise JointError(f"出力先が既に存在します（上書きしません）: {args.out}")
        nets = parse_nets(args.net)
        positions = yuki_bench.load_positions(args.fixed, args.feature_count)
        sfen_file = args.out.with_suffix(".sfen.txt")
        sfen_file.write_text("\n".join(p["sfen"] for p in positions if "sfen" in p) + "\n", encoding="utf-8")
        report = []
        base_name, base_path = nets[0]
        for name, path in nets:
            accuracy = yuki_bench.benchmark(path, positions, args.min_abs)
            bench = json.loads(run_cli(args.cli, ["bench", "--weights", str(path), "--positions", str(sfen_file), "--hard-ms", str(args.movetime_ms)])[-1])
            speed = json.loads(run_cli(args.cli, ["evalbench", "--weights", str(path), "--count", "50000"])[-1])
            row = {
                "name": name,
                "mean_abs_error_cp": accuracy["mean_abs_error_cp"],
                "sign_match_rate": accuracy["sign_match_rate"],
                "nps": bench["nps"],
                "mean_completed_depth": bench["mean_completed_depth"],
                "latency_p50_ms": bench["latency_p50_ms"],
                "latency_p95_ms": bench["latency_p95_ms"],
                "memory_bytes": bench["memory_bytes"],
                "apply_move_ns": speed["apply_move_ns"],
                "evaluate_ns": speed["evaluate_ns"],
                "refresh_ns": speed["refresh_ns"],
            }
            if name != base_name:
                result = yuki_match.run_parallel_match(
                    args.cli, ["--weights-a", str(path)], ["--weights-b", str(base_path)], args.games, args.jobs, args.nodes, args.max_plies, 31,
                    args.out.with_suffix("") / name, yuki_stats.required_games(),
                )
                row["vs_base_score_rate"] = result["rate"]
                row["vs_base"] = {"games": result["games"], "wins": result["a_win"], "losses": result["b_win"], "draws": result["draw"],
                                  "ci95": [result["lower"], result["upper"]], "verdict": result["verdict"]}
            report.append(row)
        args.out.write_text(json.dumps({"format": "kadoka.yuki_joint_bench.v1", "base": base_name, "movetime_ms": args.movetime_ms, "rows": report}, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print(args.out.read_text(encoding="utf-8"))
        return EXIT_OK
    except (JointError, yuki_match.MatchError, yuki_bench.BenchError, OSError, KeyError, json.JSONDecodeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID


if __name__ == "__main__":
    sys.exit(main())
