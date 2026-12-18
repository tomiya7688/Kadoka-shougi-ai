#!/usr/bin/env python3
"""AI Pool の usi_match 棋譜を、出所（相手）ごとに kadoka_pool_ingest へ流して replay に入れる。Issue #313。

各出所の games.jsonl を usi_records_to_tsv で TSV にし、出所の名前を相手の個体IDとして取り込む。
出所ごとに上限件数（capacity）を分けるため、出所の数だけ取り込みを実行し、応答ブロックを連結する。
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

from usi_records_to_tsv import convert

# {
#   "責務": "出所ごとの棋譜を、取り込み CLI の入力（TSV）に変えて取り込み、応答を集める",
#   "処理": ["1: 出所の棋譜を読み TSV にする", "2: kadoka_pool_ingest を標準入力に TSV を渡して実行する", "3: 応答ブロックを連結し、出所ごとの要約を返す"],
#   "引数": {"sources": "(出所名, 棋譜パス) のリスト", "ingest": "kadoka_pool_ingest の実行ファイル", "own": "自分の側（a/b）", "league": "自己リーグID", "participant": "自分の個体ID", "total": "出所ごとに取り出す件数", "seed": "取り出しの種", "capacity": "出所ごとの replay 上限"},
#   "戻り値": "(応答ブロックの文字列, 出所ごとの要約の行リスト)"
# }
def ingest_sources(sources, ingest, own, league, participant, total, seed, capacity):
    blocks = []
    summaries = []
    for name, path in sources:
        lines = list(convert(Path(path).read_text(encoding="utf-8").splitlines()))
        tsv = "\n".join(lines) + "\n"
        proc = subprocess.run(
            [str(ingest), "-", own, name, league, participant, str(total), str(seed), str(capacity)],
            input=tsv, capture_output=True, text=True,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"kadoka_pool_ingest が失敗しました（出所 {name}）: {proc.stderr.strip()}")
        blocks.append(proc.stdout)
        summaries.append(f"{name}: {proc.stderr.strip()}")
    return "".join(blocks), summaries


# {
#   "責務": "引数の出所ごとに棋譜を取り込み、応答ブロックを出力する",
#   "処理": ["1: 引数を読む（出所は name=games.jsonl の形）", "2: ingest_sources で取り込む", "3: 応答を --out へ書き、要約を標準エラーへ出す"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="AI Pool の棋譜を出所ごとに replay へ取り込む")
    parser.add_argument("--ingest", required=True, type=Path, help="kadoka_pool_ingest の実行ファイル")
    parser.add_argument("--source", action="append", required=True, help="相手の個体ID=games.jsonl のパス（複数指定可。出所名は ai_pool: が付く）")
    parser.add_argument("--own", choices=["a", "b"], default="a", help="自分の側")
    parser.add_argument("--league", required=True)
    parser.add_argument("--participant", required=True)
    parser.add_argument("--total", type=int, default=500, help="取り出す総件数（仮の値 #313）")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--capacity", type=int, default=10000, help="出所ごとの replay 上限（仮の値 #313）")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args(argv)
    sources = []
    for spec in args.source:
        if "=" not in spec:
            print(f"出所の形式が不正です: {spec}", file=sys.stderr)
            return 2
        name, path = spec.split("=", 1)
        sources.append((name, path))
    try:
        text, summaries = ingest_sources(sources, args.ingest, args.own, args.league, args.participant,
                                         args.total, args.seed, args.capacity)
    except RuntimeError as error:
        print(str(error), file=sys.stderr)
        return 1
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8")
    for line in summaries:
        print(line, file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
