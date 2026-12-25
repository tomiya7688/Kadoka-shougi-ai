#!/usr/bin/env python3
"""
{
  "責務": { "check_present_only": "現在局面だけから判断する推論器のソースに、後続局面の生成・探索・未来情報の参照が無いかを検査する（Anti-search audit）" },
  "処理": [
    "対象ディレクトリの C++ ソースとヘッダーを集める",
    "コメントと文字列リテラルを取り除く",
    "禁止トークン（後続局面の生成、探索、ロールアウト、履歴）を数える",
    "違反数を PresentOnlyViolation として表示し、0 以外なら終了コード1を返す"
  ],
  "引数": {
    "--root": "リポジトリの根（既定はこのスクリプトの2つ上）",
    "--target": "検査するディレクトリ（根からの相対パス。既定は tools/present_reasoner）"
  },
  "戻り値": { "exit_code": "違反が0なら0、1つ以上なら1、対象が無ければ2" },
  "副作用": { "なし": "ファイルを読むだけで書き換えない" },
  "補足": [
    "#414 の PresentOnlyViolation=0 を CI で機械的に確かめるための検査",
    "禁止の対象は後続局面（after_move 等）、探索（search、alpha_beta、mcts 等）、ロールアウト、PV、履歴"
  ]
}
"""

import argparse
import pathlib
import re
import sys

# 禁止トークン。語の境界で一致させ、名前の一部としての一致は数えない。
FORBIDDEN_PATTERNS = [
    (r"\bafter_move\b", "後続局面の生成"),
    (r"\bdo_move\b", "後続局面の生成"),
    (r"\bmake_move\b", "後続局面の生成"),
    (r"\bapply_move\b", "後続局面の生成"),
    (r"\bsuccessor\w*", "後続局面"),
    (r"\bsearch\w*", "探索"),
    (r"\balpha_?beta\w*", "探索"),
    (r"\bmcts\w*", "探索"),
    (r"\brollout\w*", "ロールアウト"),
    (r"\bprincipal_variation\b", "PV"),
    (r"\bengine\.hpp\b", "探索器の境界"),
    (r"\bmove_history\w*", "履歴"),
]

SOURCE_SUFFIXES = {".hpp", ".h", ".cpp", ".cc"}


def strip_comments_and_strings(text):
    """
    {
      "責務": { "strip_comments_and_strings": "C++ のコメントと文字列リテラルを空白に置き換え、トークンだけを残す" },
      "引数": { "text": "C++ のソース全体" },
      "戻り値": { "stripped": "コメントと文字列を空白にした同じ長さのソース" },
      "副作用": { "なし": "引数を変更しない" }
    }
    """
    pattern = re.compile(
        r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'',
        re.DOTALL,
    )

    def blank(match):
        return re.sub(r"[^\n]", " ", match.group(0))

    return pattern.sub(blank, text)


def scan_file(path):
    """
    {
      "責務": { "scan_file": "1つのソースファイルから禁止トークンの出現を数える" },
      "処理": [
        "ファイルを読む",
        "コメントと文字列を取り除く",
        "禁止パターンごとに出現位置を数える"
      ],
      "引数": { "path": "検査するファイル" },
      "戻り値": { "hits": "(行番号, 一致した語, 分類) の一覧" },
      "副作用": { "なし": "ファイルを読むだけ" }
    }
    """
    text = path.read_text(encoding="utf-8")
    stripped = strip_comments_and_strings(text)
    hits = []
    for line_no, line in enumerate(stripped.splitlines(), start=1):
        for pattern, label in FORBIDDEN_PATTERNS:
            for match in re.finditer(pattern, line):
                hits.append((line_no, match.group(0), label))
    return hits


def main(argv=None):
    """
    {
      "責務": { "main": "対象ディレクトリを検査し、違反数を表示して終了コードを返す" },
      "処理": [
        "引数を読む",
        "対象の全ソースを検査する",
        "違反を1件ずつ表示し、PresentOnlyViolation の件数を表示する"
      ],
      "引数": { "argv": "コマンドライン引数（省略時は sys.argv）" },
      "戻り値": { "exit_code": "違反が0なら0、1つ以上なら1、対象が無ければ2" },
      "副作用": { "標準出力": "違反と件数を表示する" }
    }
    """
    default_root = pathlib.Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="present-only 境界の検査")
    parser.add_argument("--root", default=str(default_root))
    parser.add_argument("--target", default="tools/present_reasoner")
    args = parser.parse_args(argv)

    target = pathlib.Path(args.root) / args.target
    if not target.is_dir():
        print(f"対象ディレクトリが無い: {target}")
        return 2

    files = sorted(p for p in target.rglob("*") if p.is_file() and p.suffix in SOURCE_SUFFIXES)
    if not files:
        print(f"対象のソースが無い: {target}")
        return 2

    violations = 0
    for path in files:
        for line_no, word, label in scan_file(path):
            violations += 1
            print(f"{path.relative_to(args.root)}:{line_no}: {word} ({label})")

    print(f"PresentOnlyViolation={violations}")
    return 0 if violations == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
