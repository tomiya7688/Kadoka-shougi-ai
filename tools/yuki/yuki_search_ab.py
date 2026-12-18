#!/usr/bin/env python3
"""ユキムラの探索構成（LMR・枝刈り・延長など）を、同一 compute（同一ノード数・同一重み）の対局で個別に A/B 判定する（Issue #305 実装フェーズ 8）。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

EXIT_OK = 0
EXIT_INVALID = 3
# 個別に A/B する探索の要素。各要素について「基準構成 + その要素を反転」と「基準構成」を比べる。
TOGGLES = ("pvs", "aspiration", "quiescence", "lmr", "null_move", "futility", "check_extension", "history_heuristic")


# {
#   "責務": {"AbError": "A/B の実行や入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"AbError": "CLI の実行失敗、結果の読込失敗のとき送出される"}
# }
class AbError(Exception):
    pass


# {
#   "責務": {"parse_options": "key=value,... の構成文字列を辞書にする"},
#   "処理": ["カンマで分け、= で分ける"],
#   "引数": {"text": "構成文字列（空可）"},
#   "戻り値": {"options": "キーと整数値の辞書"},
#   "エラー": {"AbError": "形式が不正なとき"}
# }
def parse_options(text: str) -> dict[str, int]:
    options: dict[str, int] = {}
    for item in filter(None, text.split(",")):
        key, sep, value = item.partition("=")
        if not sep or not value.lstrip("-").isdigit():
            raise AbError(f"構成は key=value（整数）です: {item}")
        options[key] = int(value)
    return options


# {
#   "責務": {"options_text": "構成の辞書を CLI へ渡す文字列にする"},
#   "処理": ["key=value をカンマで連ねる"],
#   "引数": {"options": "構成の辞書"},
#   "戻り値": {"text": "構成文字列"}
# }
def options_text(options: dict[str, int]) -> str:
    return ",".join(f"{key}={value}" for key, value in sorted(options.items()))


# {
#   "責務": {"score_rate": "候補（A）の得点率を返す（勝ち 1、引き分け 0.5）"},
#   "処理": ["summary の勝ち・引き分け・局数から計算する"],
#   "引数": {"summary": "a_win・b_win・draw・games を持つ辞書"},
#   "戻り値": {"rate": "得点率（0〜1）"}
# }
def score_rate(summary: dict) -> float:
    games = summary["games"]
    return (summary["a_win"] + 0.5 * summary["draw"]) / games if games else 0.0


# {
#   "責務": {"run_match": "kadoka_yuki_cli の match を実行し、出力フォルダの summary を読む"},
#   "処理": ["CLI を実行する", "summary.json を読む"],
#   "引数": {"cli": "kadoka_yuki_cli のパス", "args": "match の引数", "out_dir": "出力フォルダ"},
#   "戻り値": {"summary": "summary.json の辞書"},
#   "エラー": {"AbError": "実行に失敗したとき"}
# }
def run_match(cli: Path, args: list[str], out_dir: Path) -> dict:
    out_dir.mkdir(parents=True, exist_ok=True)
    result = subprocess.run([str(cli), "match", *args, "--out-dir", str(out_dir)], capture_output=True, text=True)
    if result.returncode != 0:
        raise AbError(f"match に失敗しました: {result.stderr.strip()}")
    return json.loads((out_dir / "summary.json").read_text(encoding="utf-8"))


# {
#   "責務": {"main": "各要素の A/B を実行し、得点率と採否を JSON で出す"},
#   "処理": ["基準構成を読む", "要素ごとに反転した構成と基準を対局させる", "得点率が基準+min_gain 以上で局数が足りれば採用候補とする"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="探索要素の個別 A/B（同一 compute）")
    parser.add_argument("--cli", required=True, type=Path)
    parser.add_argument("--weights", required=True, type=Path)
    parser.add_argument("--base-options", default="", help="基準構成（例: lmr=1,pvs=1）")
    parser.add_argument("--toggles", default=",".join(TOGGLES))
    parser.add_argument("--nodes", required=True, type=int, help="1手のノード数（同一 compute）")
    parser.add_argument("--games", required=True, type=int)
    parser.add_argument("--max-plies", required=True, type=int)
    parser.add_argument("--min-gain", required=True, type=float, help="採用に必要な得点率の改善量（#305 の仮値。実測後に定める）")
    parser.add_argument("--min-games", required=True, type=int, help="採否を出す最少局数（#305 の仮値）")
    parser.add_argument("--out", required=True, type=Path, help="結果の出力フォルダ")
    args = parser.parse_args(argv)
    try:
        base = parse_options(args.base_options)
        report = []
        for name in filter(None, args.toggles.split(",")):
            if name not in TOGGLES:
                raise AbError(f"未知の要素です: {name}")
            default_on = base.get(name, 1 if name in ("pvs", "aspiration", "quiescence", "lmr", "history_heuristic") else 0)
            variant = dict(base)
            variant[name] = 0 if default_on else 1
            summary = run_match(
                args.cli,
                ["--weights-a", str(args.weights), "--weights-b", str(args.weights), "--options-a", options_text(variant), "--options-b", options_text(base),
                 "--games", str(args.games), "--nodes", str(args.nodes), "--max-plies", str(args.max_plies)],
                args.out / name,
            )
            rate = score_rate(summary)
            verdict = "inconclusive" if summary["games"] < args.min_games else ("adopt_variant" if rate >= 0.5 + args.min_gain else ("keep_base" if rate <= 0.5 - args.min_gain else "no_difference"))
            report.append({"toggle": name, "variant_value": variant[name], "games": summary["games"], "variant_score_rate": rate, "verdict": verdict})
        (args.out / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        print(json.dumps(report, ensure_ascii=False, indent=2))
        return EXIT_OK
    except (AbError, OSError, KeyError, json.JSONDecodeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID


if __name__ == "__main__":
    sys.exit(main())
