#!/usr/bin/env python3
# {
#   責務: [check_shortcuts: 追加された行に、仮・後回しのマーカーがあれば Issue 番号が同じ行にあるか検査する]
#   処理: [1: git diff で追加行だけを集める] [2: 対象拡張子のファイルで、マーカーを含む行を探す] [3: Issue 番号（#数字）が無い行を違反として出す]
#   引数: [--base: 比較の基点（既定 origin/main）] [--head: 比較する版（既定 HEAD）]
#   戻り値: [終了コード: 違反なしは0、違反ありは1]
#   副作用: [git を読み取りで実行する。ファイルは変更しない]
#   エラー: [git が失敗した時は終了コード2]
# }
import argparse
import re
import subprocess
import sys

MARKERS = re.compile(
    r"(?<!反実)仮|暫定|TODO|FIXME|placeholder|プレースホルダ|スタブ|stub|provisional|GTEST_SKIP|DISABLED_|#if 0"
)
ISSUE_REF = re.compile(r"#\d+")
TARGET_SUFFIXES = (".cpp", ".hpp", ".h", ".py", ".sh", ".cmake", "CMakeLists.txt")
SELF_PATH = "tools/check_shortcuts.py"


# {
#   責務: [added_lines: 基点と版の差分から、ファイルごとの追加行（行番号付き）を集める]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [追加行の一覧（ファイル名・行番号・本文）]
#   副作用: [git diff を読み取りで実行する]
#   エラー: [git が失敗すると subprocess.CalledProcessError]
# }
def added_lines(base: str, head: str) -> list[tuple[str, int, str]]:
    out = subprocess.run(
        ["git", "diff", "-U0", f"{base}...{head}"],
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
    ).stdout
    result: list[tuple[str, int, str]] = []
    path = ""
    number = 0
    for line in out.splitlines():
        if line.startswith("+++ b/"):
            path = line[6:]
        elif line.startswith("@@"):
            match = re.search(r"\+(\d+)", line)
            number = int(match.group(1)) if match else 0
        elif line.startswith("+") and not line.startswith("+++"):
            result.append((path, number, line[1:]))
            number += 1
    return result


# {
#   責務: [find_violations: 追加行のうち、Issue 番号の無いマーカー行を集める]
#   引数: [lines: 追加行の一覧]
#   戻り値: [違反の一覧（ファイル名・行番号・行の本文）]
#   副作用: [なし]
#   エラー: [なし]
# }
def find_violations(lines: list[tuple[str, int, str]]) -> list[tuple[str, int, str]]:
    violations = []
    for path, number, text in lines:
        if path == SELF_PATH or not path.endswith(TARGET_SUFFIXES):
            continue
        if MARKERS.search(text) and not ISSUE_REF.search(text):
            violations.append((path, number, text.strip()))
    return violations


# {
#   責務: [main: 追加行を検査し、結果を表示して終了コードを返す]
#   引数: [argv: コマンドライン引数]
#   戻り値: [終了コード]
#   副作用: [標準出力に結果を書く]
#   エラー: [git 失敗時は2]
# }
def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", default="origin/main")
    parser.add_argument("--head", default="HEAD")
    args = parser.parse_args(argv)
    try:
        violations = find_violations(added_lines(args.base, args.head))
    except subprocess.CalledProcessError as error:
        print(f"git 失敗: {error.stderr.strip()}", file=sys.stderr)
        return 2
    if not violations:
        print("手抜き検査: 成功（追加行に Issue 番号の無い仮・後回しのマーカーは無い）")
        return 0
    print("手抜き検査: 失敗。次の追加行に Issue 番号（#NNN）を書いてください:")
    for path, number, text in violations:
        print(f"  {path}:{number}: {text}")
    return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
