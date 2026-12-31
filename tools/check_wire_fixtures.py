#!/usr/bin/env python3
# {
#   "責務": "固定した wire fixture の既存ファイルが、変更・削除・改名されていないかを検査する",
#   "処理": "基点と版の git 差分を改名検出なしで調べ、追加以外の差分を違反として表示する",
#   "引数": {"--base": "比較の基点", "--head": "比較する版"},
#   "戻り値": "違反なしは0、違反ありは1、git の失敗は2",
#   "副作用": "git を読み取りで実行し、結果を標準出力か標準エラーに書く"
# }
import argparse
import subprocess
import sys

FIXTURE_DIR = "tests/fixtures/wire_v1"


# {
#   "責務": "固定 fixture への追加以外の差分を集める",
#   "引数": {"base": "比較の基点", "head": "比較する版"},
#   "戻り値": "状態とパスの組の一覧",
#   "エラー": "git が失敗した場合は subprocess.CalledProcessError"
# }
def find_violations(base: str, head: str) -> list[tuple[str, str]]:
    out = subprocess.run(
        ["git", "diff", "--name-status", "--no-renames", "-z", f"{base}...{head}", "--", FIXTURE_DIR],
        check=True,
        capture_output=True,
        text=True,
        encoding="utf-8",
    ).stdout
    fields = out.split("\0")
    return [(status, path) for status, path in zip(fields[0::2], fields[1::2]) if status != "A"]


# {
#   "責務": "引数を読み、検査結果を表示する",
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="check frozen wire fixtures")
    parser.add_argument("--base", default="origin/main")
    parser.add_argument("--head", default="HEAD")
    args = parser.parse_args(argv)
    try:
        violations = find_violations(args.base, args.head)
    except subprocess.CalledProcessError as error:
        print(f"git diff failed: {error.stderr}", file=sys.stderr)
        return 2
    for status, path in violations:
        print(f"frozen wire fixture changed ({status}): {path}")
    if violations:
        print("add a new schema version directory instead (doc/specifications/WIRE_COMPATIBILITY_FIXTURES.md)")
        return 1
    print("frozen wire fixtures: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
