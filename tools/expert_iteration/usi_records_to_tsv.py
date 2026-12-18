"""usi_match の棋譜（games.jsonl）を、kadoka_pool_ingest が読む TSV（先手が a か、結果、手順）に変える。Issue #313。"""

from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Iterable, Iterator


# {
#   "責務": "棋譜の JSON 行を、先手が a か・結果・手順の TSV 行にする",
#   "処理": ["1: JSON を読む", "2: 先手が a なら 1、b なら 0 にする", "3: 手順を空白区切りにする"],
#   "引数": {"lines": "games.jsonl の行"},
#   "戻り値": "TSV の行の列"
# }
def convert(lines: Iterable[str]) -> Iterator[str]:
    for line in lines:
        line = line.strip()
        if not line:
            continue
        record = json.loads(line)
        a_black = "1" if record["a_is_black"] else "0"
        yield "\t".join([a_black, record["result"], " ".join(record["moves"])])


# {
#   "責務": "棋譜ファイルを TSV にして標準出力へ書く",
#   "処理": ["1: 引数の棋譜を読む", "2: convert で TSV にする"],
#   "引数": {"argv": "棋譜のパス"},
#   "戻り値": "終了コード"
# }
def main(argv=None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    if len(args) != 1:
        print("usage: usi_records_to_tsv.py <games.jsonl>", file=sys.stderr)
        return 2
    with Path(args[0]).open(encoding="utf-8") as handle:
        for row in convert(handle):
            print(row)
    return 0


if __name__ == "__main__":
    sys.exit(main())
