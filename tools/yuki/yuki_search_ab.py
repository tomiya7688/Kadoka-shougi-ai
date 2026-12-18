#!/usr/bin/env python3
"""ユキムラの探索構成（LMR・枝刈り・延長など）を、同一 compute（同一ノード数・同一重み）の対局で個別に A/B 判定する（Issue #305 実装フェーズ 8）。判定は得点率の 95% 信頼区間（yuki_stats）。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import yuki_match  # noqa: E402
import yuki_stats  # noqa: E402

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
#   "責務": {"main": "各要素の A/B を実行し、得点率と採否を JSON で出す"},
#   "処理": ["基準構成を読む", "要素ごとに反転した構成と基準を対局させる", "得点率の 95% 信頼区間で判定する（下限が 0.5 超で採用候補、上限が 0.5 未満で不採用、局数不足は判定不能）"],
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
    parser.add_argument("--games", type=int, default=400, help="要素ごとの総局数（jobs x 2 の倍数。統計判定は yuki_stats の 95% 信頼区間）")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--max-plies", required=True, type=int)
    parser.add_argument("--min-games", type=int, default=yuki_stats.required_games(), help="判定に必要な局数（既定は得点率の差 0.05 を 95% で検出する局数）")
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
            result = yuki_match.run_parallel_match(
                args.cli, ["--weights-a", str(args.weights), "--options-a", options_text(variant)], ["--weights-b", str(args.weights), "--options-b", options_text(base)],
                args.games, args.jobs, args.nodes, args.max_plies, 1, args.out / name, args.min_games,
            )
            report.append({"toggle": name, "variant_value": variant[name], "games": result["games"], "variant_score_rate": result["rate"],
                           "ci95": [result["lower"], result["upper"]], "verdict": result["verdict"]})
        (args.out / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        print(json.dumps(report, ensure_ascii=False, indent=2))
        return EXIT_OK
    except (AbError, yuki_match.MatchError, OSError, KeyError, json.JSONDecodeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID


if __name__ == "__main__":
    sys.exit(main())
