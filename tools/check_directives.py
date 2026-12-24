#!/usr/bin/env python3
# {
#   "責務": {
#     "check_directives.py": "USER_DIRECTIVES.md の番号付き指示（- D-NN 形式）が形式どおりに並んでいるかを検査する"
#   },
#   "処理": [
#     "対象ファイルを読む（引数省略時は doc/development/USER_DIRECTIVES.md）",
#     "行頭が「- D-NN 」の項目を集め、番号と本文を取り出す",
#     "番号が D-01 から欠けず、重複がないかを調べる",
#     "各項目の本文が空でないかを調べる",
#     "「## 要約」「## 使い方」「## 未解決」の見出しが存在するかを調べる",
#     "問題がなければ件数を表示して終了コード0、問題があれば理由を1行ずつ表示して終了コード1を返す"
#   ],
#   "引数": {
#     "path": "検査するファイルのパス（省略時は doc/development/USER_DIRECTIVES.md）"
#   },
#   "戻り値": {
#     "exit_code": "0: 問題なし、1: 問題あり、または読めない"
#   },
#   "エラー": {
#     "FileNotFound": "対象ファイルが存在しない",
#     "OSError": "対象ファイルを読めない"
#   },
#   "補足": [
#     "標準ライブラリのみを使う",
#     "番号は2桁の数字（D-01 から D-99）を前提とする"
#   ]
# }

import argparse
import re
import sys
from pathlib import Path

# プロジェクトのルート（tools/ の親）
REPO_ROOT = Path(__file__).resolve().parents[1]
# 既定の検査対象ファイル
DEFAULT_PATH = REPO_ROOT / "doc" / "development" / "USER_DIRECTIVES.md"
# 指示項目の行頭形式（「- D-NN 」で始まり、後ろに本文が続く）
ITEM_PATTERN = re.compile(r"^- D-(\d{2}) (.*)$")
# 必須の見出し
REQUIRED_HEADINGS = ["要約", "使い方", "未解決"]


# 関数の目的: 指示ファイルの全項目を検査し、問題の理由を集める
# 引数: lines は指示ファイルの各行、戻り値は (項目数, 問題の理由の一覧)
def check_lines(lines):
    # 問題の理由を溜めるリスト
    problems = []
    # 見つかった番号の順序付きリスト
    numbers = []
    # 本文が空の番号の一覧
    empty_numbers = []
    # 見出しの一覧（## の後ろの文字列）
    headings = set()

    for line in lines:
        # 行末の改行を取り除く
        text = line.rstrip("\r\n")
        # 見出しを集める
        if text.startswith("## "):
            headings.add(text[3:].strip())
            continue
        # 指示項目の行かを判定する
        match = ITEM_PATTERN.match(text)
        if match is None:
            continue
        number = int(match.group(1))
        numbers.append(number)
        # 本文の空白を除いて空かを調べる
        if match.group(2).strip() == "":
            empty_numbers.append(number)

    # 項目が1件もなければ検査できないので問題とする
    if not numbers:
        problems.append("指示項目（- D-NN 形式）が1件もありません")
        return 0, problems

    # 重複を調べる（同じ番号が2回以上出た場合に1回だけ報告する）
    reported_duplicates = set()
    for number in numbers:
        if numbers.count(number) > 1 and number not in reported_duplicates:
            reported_duplicates.add(number)
            problems.append(f"D-{number:02d} が重複しています")

    # D-01 から最大番号までの連番に欠けがないかを調べる
    present = set(numbers)
    for number in range(1, max(numbers) + 1):
        if number not in present:
            problems.append(f"D-{number:02d} が欠けています")

    # 本文が空の項目を報告する
    for number in empty_numbers:
        problems.append(f"D-{number:02d} の本文が空です")

    # 必須見出しの存在を調べる（見出しの後ろに補足が付く場合も、名前で始まれば存在とみなす）
    for heading in REQUIRED_HEADINGS:
        if not any(title.startswith(heading) for title in headings):
            problems.append(f"見出し「## {heading}」がありません")

    return len(numbers), problems


# 関数の目的: 指定ファイルを読み込んで検査し、結果を表示して終了コードを返す
# 引数: path は検査するファイルのパス
# 戻り値: 問題がなければ0、問題があれば1
def run(path):
    # ファイルを読む（存在しない・読めない場合は理由を表示して1を返す）
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
    except FileNotFoundError:
        print(f"対象ファイルが存在しません: {path}")
        return 1
    except OSError as error:
        print(f"対象ファイルを読めません: {path} ({error})")
        return 1

    count, problems = check_lines(lines)
    # 問題があれば1行ずつ理由を表示して1を返す
    if problems:
        for problem in problems:
            print(problem)
        return 1

    print(f"directives ok: {count} 件")
    return 0


# 関数の目的: コマンドライン引数を読み、検査を実行する
# 引数: なし（sys.argv を使う）
# 戻り値: 終了コード
def main():
    parser = argparse.ArgumentParser(description="USER_DIRECTIVES.md の形式を検査する")
    parser.add_argument(
        "path",
        nargs="?",
        default=str(DEFAULT_PATH),
        help="検査するファイル（省略時は doc/development/USER_DIRECTIVES.md）",
    )
    args = parser.parse_args()
    return run(Path(args.path))


if __name__ == "__main__":
    sys.exit(main())
