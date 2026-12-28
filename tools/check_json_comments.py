"""C++ の JSON 風コメント（`/* { ... } */`）が有効な JSON かを検査する。"""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

BLOCK_PATTERN = re.compile(r"/\*(.*?)\*/", re.S)
STAR_LINE_PATTERN = re.compile(r"^\s*\*\s", re.M)
CPP_SUFFIXES = (".cpp", ".cc", ".cxx", ".hpp", ".hh", ".h")


# {
#   責務: [find_cpp_files: 変更された C++ ファイルの一覧を git から取得する]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [paths: 相対パスの一覧]
# }
def find_cpp_files(base: str, head: str) -> list[str]:
    result = subprocess.run(
        ["git", "diff", "--name-only", "--diff-filter=d", f"{base}...{head}", "--"],
        capture_output=True,
        text=True,
        check=True,
    )
    return [path for path in result.stdout.split() if path.endswith(CPP_SUFFIXES)]


# {
#   責務: [check_file: 1ファイル内のJSON風コメントを検査する]
#   引数: [path: 検査するファイル]
#   戻り値: [results: (行番号, 失敗理由) の一覧。有効なコメントは含めない]
# }
def check_file(path: Path) -> tuple[int, list[tuple[int, str]]]:
    text = path.read_text(encoding="utf-8")
    total = 0
    failures: list[tuple[int, str]] = []
    for match in BLOCK_PATTERN.finditer(text):
        body = match.group(1)
        # 波括弧で始まるコメントだけを JSON 風コメントとして扱う。
        if not body.lstrip().startswith("{"):
            continue
        total += 1
        line = text.count("\n", 0, match.start()) + 1
        try:
            json.loads(body)
        except json.JSONDecodeError as error:
            failures.append((line, str(error)[:80]))
    return total, failures


# {
#   責務: [main: 変更されたC++ファイルのJSON風コメントを検査し、結果を表示する]
#   引数: [argv: 基点（省略時 origin/main）と版（省略時 HEAD）、または検査するファイル]
#   戻り値: [exit_code: 無効なコメントが無ければ0]
# }
def main(argv: list[str]) -> int:
    if argv and argv[0] == "--files":
        paths = argv[1:]
    else:
        base = argv[0] if argv else "origin/main"
        head = argv[1] if len(argv) > 1 else "HEAD"
        paths = find_cpp_files(base, head)
    total = 0
    invalid = 0
    for name in paths:
        count, failures = check_file(Path(name))
        total += count
        for line, reason in failures:
            invalid += 1
            print(f"{name}:{line}: 無効なJSON風コメント: {reason}")
    print(f"JSON風コメント: 件数={total} 無効={invalid} 対象ファイル={len(paths)}")
    return 1 if invalid else 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
