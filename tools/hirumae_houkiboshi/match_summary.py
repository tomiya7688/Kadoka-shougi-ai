#!/usr/bin/env python3
"""usi_match の games.jsonl から、エンジン a（真昼のほうき星）の勝率と Wilson 区間を求める（#308）。

引き分けは 0.5 勝として数える（benchmark.wilson_interval と同じ規則）。
同一計算量の A/B と、相手をずらした評価（held-out）の結果を JSON で書き出す。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from benchmark import wilson_interval  # noqa: E402


class SummaryError(ValueError):
    pass


# {
#   "責務": {"summarize": "games.jsonl の対局から、エンジン a の勝率・Wilson 区間・結果の内訳を作る"},
#   "処理": ["各局の結果を a から見た勝ち（1）・引き分け（0.5）・負け（0）にする", "勝数と対局数から Wilson 区間を求める", "結果と終了理由の件数を数える"],
#   "引数": {"records": "1 局ごとの辞書の列（result・a_is_black を含む）"},
#   "戻り値": {"summary": "games・a_points・rate・interval・results を含む辞書"},
#   "エラー": {"SummaryError": "局が空、または result が不明な時に送出される"}
# }
def summarize(records: list[dict[str, Any]]) -> dict[str, Any]:
    if not records:
        raise SummaryError("局がありません")
    points = 0.0
    results: dict[str, int] = {}
    for record in records:
        result = record.get("result")
        if result not in ("a_win", "b_win", "draw"):
            raise SummaryError(f"未知の結果です: {result}")
        results[result] = results.get(result, 0) + 1
        if result == "draw":
            points += 0.5
        elif result == "a_win":
            points += 1.0
    games = len(records)
    low, high = wilson_interval(points, games)
    return {
        "games": games,
        "a_points": points,
        "rate": points / games,
        "interval": [low, high],
        "results": results,
    }


# {
#   "責務": {"main": "games.jsonl を読み、勝率の要約を JSON で表示または書き出す"},
#   "処理": ["引数を読む", "局を読む", "要約を作って出力する"],
#   "引数": {"argv": "コマンドライン引数（games.jsonl・出力先（省略可））"},
#   "戻り値": {"status": "正常終了なら 0"},
#   "副作用": ["出力先が指定されていれば書き出す"],
#   "エラー": {"SystemExit": "引数や局の形式が不正な時"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("games", type=Path)
    parser.add_argument("--output", type=Path, default=None)
    args = parser.parse_args(argv)
    records = [json.loads(line) for line in args.games.read_text(encoding="utf-8").splitlines() if line.strip()]
    summary = summarize(records)
    text = json.dumps(summary, ensure_ascii=False, indent=1)
    if args.output is not None:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
