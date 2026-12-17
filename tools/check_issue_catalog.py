"""Issue カタログの網羅性と完了条件の記録を検査する。

責務: 開いている Issue 番号の一覧と doc/ai_catalog の記述を突き合わせ、
      漏れ・重複・未記入の完了条件を検出する。
処理: カタログの「### #番号」見出しを集め、各 Issue の完了条件（「- [x]」「- [ ]」行）に
      状態（実装場所あり / 未実装 / テストなし）が書かれているかを確認する。
引数: --open-list 開いている Issue 番号を1行1件で書いたファイル（省略時はカタログ内の番号だけを検査）。
戻り値: 問題が無ければ 0、あれば 1 と理由を標準出力へ出す。
副作用: なし（読み取りのみ）。
エラー: 番号を読めない行があれば理由を出して 1 を返す。
補足: 番号の一覧は GitHub から `gh api` で取得して渡す。CI で使う場合は同じ形式のファイルを渡す。
"""

import argparse
import glob
import os
import re
import sys

CATALOG_DIR = os.path.join(os.path.dirname(__file__), "..", "doc", "ai_catalog")
HEADING = re.compile(r"^### #(\d+)\b")
CONDITION = re.compile(r"^\s*-\s*\[([ xX])\]\s*(.+)$")
STATUS_MARK = re.compile(r"（[^）]*(実装場所|未実装|テスト)[^）]*）")


def collect_catalog(paths):
    """カタログの見出し番号と、各 Issue の完了条件行を集める。

    引数: paths（カタログの Markdown パス一覧）
    戻り値: {番号: [(完了条件の行, 状態が書かれているか)]}, 重複番号のリスト
    """
    found = {}
    dups = []
    for path in paths:
        current = None
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                m = HEADING.match(line)
                if m:
                    current = int(m.group(1))
                    if current in found:
                        dups.append(current)
                    found.setdefault(current, [])
                    continue
                c = CONDITION.match(line)
                if c and current is not None:
                    found[current].append((c.group(2), bool(STATUS_MARK.search(line))))
    return found, dups


def main():
    """コマンドライン引数を読み、カタログを検査して結果を出す。

    引数: なし（sys.argv を読む）
    戻り値: 終了コード（0: 問題なし、1: 問題あり）
    """
    ap = argparse.ArgumentParser()
    ap.add_argument("--open-list", help="開いている Issue 番号の一覧ファイル（1行1件）")
    args = ap.parse_args()

    paths = sorted(glob.glob(os.path.join(CATALOG_DIR, "ISSUES_*.md")))
    found, dups = collect_catalog(paths)
    problems = []

    if dups:
        problems.append(f"重複した Issue 番号: {sorted(set(dups))}")

    if args.open_list:
        wanted = set()
        with open(args.open_list, encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if not s:
                    continue
                if not s.isdigit():
                    print(f"番号を読めない行: {s!r}")
                    return 1
                wanted.add(int(s))
        missing = sorted(wanted - set(found))
        extra = sorted(set(found) - wanted)
        if missing:
            problems.append(f"カタログに無い Issue（{len(missing)} 件）: {missing}")
        if extra:
            problems.append(f"開いていない Issue がカタログにある（{len(extra)} 件）: {extra}")

    for num, conds in sorted(found.items()):
        if not conds:
            problems.append(f"#{num}: 完了条件が1件も書かれていません")
        for text, has_status in conds:
            if not has_status:
                problems.append(f"#{num}: 状態（実装場所 / 未実装 / テスト）が無い完了条件: {text[:60]}")

    if problems:
        for p in problems:
            print(p)
        print(f"問題 {len(problems)} 件")
        return 1
    print(f"問題なし（Issue {len(found)} 件）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
