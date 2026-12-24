"""作業単位の評価を一括で実行し、証跡表を出す。

機械的に判定できる項目（設計書・リンク・整形・JSON風コメント・ビルドとテスト）を順に実行する。
未実行の項目は「未実施」と書き、成功扱いにしない。
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TARGET_CHANGED_LINES = 5000
TAIL_LINES = 12


@dataclass
class Check:
    name: str
    status: str  # 成功 / 失敗 / 未実施
    detail: str = ""
    log_tail: list[str] = field(default_factory=list)


# {
#   責務: [run: コマンドを実行し、結果の末尾だけを保持する]
#   引数: [argv: 実行するコマンド] [cwd: 作業ディレクトリ] [env: 追加の環境変数]
#   戻り値: [result: 終了コードと出力の末尾]
# }
def run(argv: list[str], cwd: Path = ROOT, env: dict[str, str] | None = None) -> tuple[int, list[str]]:
    merged = dict(os.environ)
    if env:
        merged.update(env)
    proc = subprocess.run(argv, cwd=cwd, env=merged, capture_output=True, text=True)
    output = (proc.stdout + proc.stderr).splitlines()
    return proc.returncode, output[-TAIL_LINES:]


# {
#   責務: [changed_files: 基点から版までに変更されたファイルを取得する]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [paths: 変更されたファイルの相対パス]
# }
def changed_files(base: str, head: str) -> list[str]:
    out = subprocess.run(
        ["git", "diff", "--name-only", "--diff-filter=d", f"{base}...{head}", "--"],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    return [line for line in out.splitlines() if line]


# {
#   責務: [changed_lines: 変更行数（追加と削除の合計）を数える]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [total: 変更行数]
# }
def changed_lines(base: str, head: str) -> int:
    out = subprocess.run(
        ["git", "diff", "--numstat", f"{base}...{head}", "--"],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    total = 0
    for line in out.splitlines():
        added, removed, _ = line.split("\t", 2)
        if added.isdigit():
            total += int(added) + int(removed)
    return total


# {
#   責務: [check_docs: 設計書の必須見出し・目次・要約を検査する]
#   戻り値: [check: 検査結果]
# }
def check_docs() -> Check:
    code, tail = run([sys.executable, "tools/check_docs.py", "doc"])
    return Check("設計書（check_docs）", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_links: 変更された文書と目次のリンク切れを検査する]
#   引数: [files: 検査する文書の一覧]
#   戻り値: [check: 検査結果]
# }
def check_links(files: list[str]) -> Check:
    targets = [name for name in files if name.endswith(".md")]
    if not targets:
        return Check("リンク（check_links）", "未実施", "変更された Markdown が無い")
    code, tail = run([sys.executable, "tools/check_links.py", *targets])
    return Check("リンク（check_links）", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_issue_catalog: Issue カタログの網羅性と完了条件の記録を検査する]
#   処理: [tools/check_issue_catalog.py を --open-list なしで実行する（ネットワークを使わない）]
#   引数: なし
#   戻り値: [check: 検査結果]
# }
def check_issue_catalog() -> Check:
    code, tail = run([sys.executable, "tools/check_issue_catalog.py"])
    return Check("Issue カタログ（check_issue_catalog）", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_markdown: 変更された Markdown の整形を検査する]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [check: 検査結果]
# }
def check_markdown(base: str, head: str) -> Check:
    env = {"BASE_SHA": base, "HEAD_SHA": head}
    code, tail = run([sys.executable, "tools/check_markdown_format.py"], env=env)
    return Check("Markdown整形", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_clang_format: 変更された C++ ファイルが clang-format に従うかを検査する]
#   引数: [files: 変更されたファイルの一覧]
#   戻り値: [check: 検査結果]
# }
def check_clang_format(files: list[str]) -> Check:
    cpp = [name for name in files if name.endswith((".cpp", ".hpp", ".h", ".cc"))]
    if not cpp:
        return Check("C++整形（clang-format）", "未実施", "変更された C++ が無い")
    if shutil.which("clang-format") is None:
        return Check("C++整形（clang-format）", "未実施", "clang-format が無い")
    code, tail = run(["clang-format", "--dry-run", "--Werror", *cpp])
    return Check("C++整形（clang-format）", "成功" if code == 0 else "失敗", f"{len(cpp)} ファイル", tail)


# {
#   責務: [check_cmake_format: 変更された CMake ファイルの整形を検査する（CI と同じ検査）]
#   引数: [files: 変更されたファイルの一覧]
#   戻り値: [check: 検査結果]
# }
def check_cmake_format(files: list[str]) -> Check:
    targets = [name for name in files if Path(name).name == "CMakeLists.txt" or name.endswith(".cmake")]
    if not targets:
        return Check("CMake整形（cmake-format）", "未実施", "変更された CMake が無い")
    if shutil.which("cmake-format") is None:
        return Check("CMake整形（cmake-format）", "未実施", "cmake-format が無い")
    code, tail = run(["cmake-format", "--check", *targets])
    return Check("CMake整形（cmake-format）", "成功" if code == 0 else "失敗", f"{len(targets)} ファイル", tail)


# {
#   責務: [check_json_comments: 変更された C++ のJSON風コメントを検査する]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [check: 検査結果]
# }
def check_json_comments(base: str, head: str) -> Check:
    code, tail = run([sys.executable, "tools/check_json_comments.py", base, head])
    return Check("JSON風コメント", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_shortcuts: 追加行の後回しのマーカーに Issue 番号があるかを検査する]
#   引数: [base: 比較の基点] [head: 比較する版]
#   戻り値: [検査結果]
#   副作用: [なし（読み取りのみ）]
#   エラー: [なし]
# }
def check_shortcuts(base: str, head: str) -> Check:
    code, tail = run([sys.executable, "tools/check_shortcuts.py", "--base", base, "--head", head])
    return Check("手抜き検査（check_shortcuts）", "成功" if code == 0 else "失敗", log_tail=tail)


# {
#   責務: [check_build_and_tests: 指定した build ディレクトリでビルドとテストを実行する]
#   引数: [build_dir: build ディレクトリ（省略時は未実施）]
#   戻り値: [checks: ビルドとテストの検査結果]
# }
def check_build_and_tests(build_dir: str | None) -> list[Check]:
    if not build_dir:
        reason = "--build-dir が指定されていない"
        return [Check("ビルド", "未実施", reason), Check("テスト（ctest）", "未実施", reason)]
    path = (ROOT / build_dir).resolve()
    if not (path / "CMakeCache.txt").exists():
        reason = f"{build_dir} に CMakeCache.txt が無い"
        return [Check("ビルド", "未実施", reason), Check("テスト（ctest）", "未実施", reason)]
    code, tail = run(["cmake", "--build", str(path), "-j"])
    build = Check("ビルド", "成功" if code == 0 else "失敗", str(path), tail)
    if code != 0:
        return [build, Check("テスト（ctest）", "未実施", "ビルドが失敗した")]
    code, tail = run(["ctest", "--test-dir", str(path), "--output-on-failure", "-j"])
    return [build, Check("テスト（ctest）", "成功" if code == 0 else "失敗", str(path), tail)]


# {
#   責務: [render: 証跡表とペース（変更行数）を Markdown で作る]
#   引数: [checks: 検査結果] [lines: 変更行数] [files: 変更ファイル数]
#   戻り値: [text: 表示する Markdown]
# }
def render(checks: list[Check], lines: int, files: int) -> str:
    rows = ["| 項目 | 結果 | 詳細 |", "| --- | --- | --- |"]
    for check in checks:
        rows.append(f"| {check.name} | {check.status} | {check.detail or '-'} |")
    percent = lines * 100 // TARGET_CHANGED_LINES
    rows.append("")
    rows.append(
        f"変更: {files} ファイル / {lines} 行（目安 {TARGET_CHANGED_LINES} 行に対して {percent}%。目安は上限ではない）"
    )
    for check in checks:
        if check.status == "失敗" and check.log_tail:
            rows.append("")
            rows.append(f"### 失敗: {check.name}（末尾 {TAIL_LINES} 行）")
            rows.extend(check.log_tail)
    return "\n".join(rows)


# {
#   責務: [main: 指定された基点と版で全評価を実行し、証跡表を表示する]
#   引数: [argv: --base --head --build-dir]
#   戻り値: [exit_code: 失敗が1つも無ければ0。未実施は失敗としない]
# }
def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", default="origin/main", help="比較の基点")
    parser.add_argument("--head", default="HEAD", help="比較する版")
    parser.add_argument("--build-dir", default=None, help="ビルドとテストに使う build ディレクトリ")
    args = parser.parse_args(argv)

    files = changed_files(args.base, args.head)
    lines = changed_lines(args.base, args.head)
    checks = [
        check_docs(),
        check_links(files),
        check_issue_catalog(),
        check_markdown(args.base, args.head),
        check_clang_format(files),
        check_cmake_format(files),
        check_json_comments(args.base, args.head),
        check_shortcuts(args.base, args.head),
        *check_build_and_tests(args.build_dir),
    ]
    print(render(checks, lines, len(files)))
    return 1 if any(check.status == "失敗" for check in checks) else 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
