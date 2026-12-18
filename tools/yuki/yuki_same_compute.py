#!/usr/bin/env python3
"""雪の村の死神ユキムラの同一 compute の A/B 判定（Issue #305 完了条件「same-compute A/B」、矛盾 03 の決定）。

比較の正は同一ノード数・同一ハッシュ容量・同一スレッド数の対局（同時間は参考値）。
各フォルダの compute.json が一致しないときは判定しない。一致したら yuki_promotion の判定へ渡す。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import yuki_promotion

COMPUTE_FORMAT = "kadoka.yuki_compute.v1"
# 同一 compute の比較に使う項目（矛盾 03 の決定: ノード数・ハッシュ容量・スレッド数。同時間は含めない）。
COMPUTE_KEYS = ("node_limit", "hash_mb", "threads")
EXIT_INVALID = 3


# {
#   "責務": {"ComputeError": "同一 compute の判定に必要な記録の不備や不一致を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ComputeError": "compute.json が無い・不正、または A と B の compute が一致しないときに送出される"}
# }
class ComputeError(Exception):
    pass


# {
#   "責務": {"load_compute": "フォルダの compute.json を読み、形式と項目を検査する"},
#   "処理": ["JSON として読む", "format と COMPUTE_KEYS の整数（1 以上）を検査する"],
#   "引数": {"folder": "対局結果のフォルダ"},
#   "戻り値": {"compute": "COMPUTE_KEYS を持つ辞書"},
#   "エラー": {"ComputeError": "読めない、形式が違う、または項目が不正なとき"}
# }
def load_compute(folder: Path) -> dict:
    path = folder / "compute.json"
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ComputeError(f"compute.json を読めません: {path} ({error})") from error
    if not isinstance(data, dict) or data.get("format") != COMPUTE_FORMAT:
        raise ComputeError(f"compute.json の format が {COMPUTE_FORMAT} ではありません: {path}")
    for key in COMPUTE_KEYS:
        value = data.get(key)
        if type(value) is not int or value < 1:
            raise ComputeError(f"compute.json の {key} は 1 以上の整数です: {path}")
    return {key: data[key] for key in COMPUTE_KEYS}


# {
#   "責務": {"check_same_compute": "A と B の compute が同一か確かめ、一致しなければ例外にする"},
#   "処理": ["両フォルダの compute.json を読む", "COMPUTE_KEYS の全項目が一致するか比べる"],
#   "引数": {"before": "学習前（A）のフォルダ", "after": "学習後（B）のフォルダ"},
#   "戻り値": {"compute": "一致した compute の辞書"},
#   "エラー": {"ComputeError": "読めない、または compute が一致しないとき"}
# }
def check_same_compute(before: Path, after: Path) -> dict:
    left = load_compute(before)
    right = load_compute(after)
    mismatched = [key for key in COMPUTE_KEYS if left[key] != right[key]]
    if mismatched:
        raise ComputeError(f"compute が一致しません（判定しない）: {', '.join(mismatched)}")
    return left


# {
#   "責務": {"main": "同一 compute を確かめてから、ユキムラの昇格判定（yuki_promotion）を実行する"},
#   "処理": ["--before-dir と --after-dir を読む", "check_same_compute で一致を確かめる", "残りの引数と summary.json を yuki_promotion.main へ渡す"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）。残りは yuki_promotion の引数"},
#   "戻り値": {"exit_code": "yuki_promotion の終了コード（採用 0、戻し 1、判定不能 2）。compute の不一致や不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="同一 compute の A/B 判定（yuki_promotion へ渡す）")
    parser.add_argument("--before-dir", required=True, type=Path)
    parser.add_argument("--after-dir", required=True, type=Path)
    args, rest = parser.parse_known_args(argv)
    try:
        check_same_compute(args.before_dir, args.after_dir)
    except ComputeError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    promotion_argv = ["--before", str(args.before_dir / "summary.json"), "--after", str(args.after_dir / "summary.json")] + rest
    return yuki_promotion.main(promotion_argv)


if __name__ == "__main__":
    sys.exit(main())
