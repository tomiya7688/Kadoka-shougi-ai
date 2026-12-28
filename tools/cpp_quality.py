"""変更した C++ ファイルへ clang-format と clang-tidy を実行する（CMake の品質ターゲットの実体）。"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

# CI の整形検査と同じ拡張子を対象にする。
SOURCE_SUFFIXES = (".cpp",)
HEADER_SUFFIXES = (".hpp", ".h")
INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.M)


# {
#   "責務": {"git_paths": "gitが返すNUL区切りのパス一覧を読み取る"},
#   "処理": ["gitを実行する", "NUL区切りで分割する"],
#   "引数": {"root": "リポジトリのルート", "args": "gitへ渡す引数"},
#   "戻り値": {"paths": "ルートからの相対パスの一覧"},
#   "エラー": {"CalledProcessError": "gitが失敗した"}
# }
def git_paths(root: Path, *args: str) -> list[str]:
    output = subprocess.run(["git", "-C", str(root), *args], capture_output=True, check=True).stdout
    return [item.decode("utf-8") for item in output.split(b"\0") if item]


# {
#   "責務": {"changed_files": "基点から変更されたC++ファイルを列挙する"},
#   "処理": ["分岐点を求める", "分岐点と作業ツリーの差分を取る", "未追跡ファイルを加えて拡張子で絞る"],
#   "引数": {"root": "リポジトリのルート", "base": "比較の基点となる版"},
#   "戻り値": {"paths": "重複のない相対パスの一覧（名前順）"},
#   "エラー": {"CalledProcessError": "基点が解決できないなど、gitが失敗した"}
# }
def changed_files(root: Path, base: str) -> list[str]:
    merge_base = subprocess.run(
        ["git", "-C", str(root), "merge-base", base, "HEAD"], capture_output=True, text=True, check=True
    ).stdout.strip()
    paths = git_paths(root, "diff", "-z", "--name-only", "--diff-filter=ACMR", merge_base, "--")
    paths += git_paths(root, "ls-files", "-z", "--others", "--exclude-standard")
    return sorted({path for path in paths if path.endswith(SOURCE_SUFFIXES + HEADER_SUFFIXES)})


# {
#   "責務": {"included_names": "ソースが直接または間接にincludeするファイル名を集める"},
#   "処理": ["include行を読む", "同じファイル名のリポジトリ内ヘッダーを再帰的にたどる"],
#   "引数": {"source": "起点のソースファイル", "headers": "ファイル名からヘッダーのパス一覧への対応"},
#   "戻り値": {"names": "includeされるファイル名の集合"},
#   "補足": ["ファイル名だけで対応させるため、対象を多めに選ぶ"]
# }
def included_names(source: Path, headers: dict[str, list[Path]]) -> set[str]:
    names: set[str] = set()
    pending = [source]
    while pending:
        text = pending.pop().read_text(encoding="utf-8", errors="replace")
        for include in INCLUDE_PATTERN.findall(text):
            name = include.rsplit("/", 1)[-1]
            if name not in names:
                names.add(name)
                pending.extend(headers.get(name, []))
    return names


# {
#   "責務": {"select_lint_targets": "clang-tidyへ渡す翻訳単位を選ぶ"},
#   "処理": ["変更されたソースを選ぶ", "変更されたヘッダーをincludeする翻訳単位を加える", "解析できない変更ファイルを集める"],
#   "引数": {"root": "リポジトリのルート", "changed": "変更されたC++ファイル", "database": "compile_commands.jsonの内容"},
#   "戻り値": [
#     "解析する翻訳単位の絶対パス一覧",
#     "どの翻訳単位でも解析できない変更ファイルの一覧"
#   ]
# }
def select_lint_targets(root: Path, changed: list[str], database: list[dict]) -> tuple[list[str], list[str]]:
    units = {(Path(entry["directory"]) / entry["file"]).resolve() for entry in database}
    headers: dict[str, list[Path]] = {}
    tracked = git_paths(root, "ls-files", "-z", "--cached", "--others", "--exclude-standard")
    for path in tracked:
        if path.endswith(HEADER_SUFFIXES) and (root / path).is_file():
            headers.setdefault(Path(path).name, []).append(root / path)

    selected: set[Path] = set()
    uncovered: list[str] = []
    changed_headers: list[str] = []
    for path in changed:
        if path.endswith(HEADER_SUFFIXES):
            changed_headers.append(path)
        elif (root / path).resolve() in units:
            selected.add((root / path).resolve())
        else:
            uncovered.append(path)

    if changed_headers:
        includes = {unit: included_names(unit, headers) for unit in units if unit.is_file()}
        for path in changed_headers:
            users = {unit for unit, names in includes.items() if Path(path).name in names}
            if users:
                selected |= users
            else:
                uncovered.append(path)
    return sorted(str(unit) for unit in selected), sorted(uncovered)


# {
#   "責務": {"run_format": "変更ファイルを整形する、または整形の違反を検査する"},
#   "引数": {"root": "リポジトリのルート", "changed": "変更されたC++ファイル", "tool": "clang-formatの実行名", "write": "真なら書き換える"},
#   "処理": ["モードに応じた引数を組み立てる", "clang-formatを実行する"],
#   "戻り値": {"exit_code": "clang-formatの終了コード"},
#   "副作用": {"作業ツリー": "writeが真なら変更ファイルを書き換える"}
# }
def run_format(root: Path, changed: list[str], tool: str, write: bool) -> int:
    mode = ["-i"] if write else ["--dry-run", "--Werror"]
    return subprocess.run([tool, *mode, "--", *changed], cwd=root).returncode


# {
#   "責務": {"run_lint": "変更に関係する翻訳単位をclang-tidyで解析する"},
#   "処理": ["compile_commands.jsonを読む", "翻訳単位を選ぶ", "clang-tidyを実行する", "解析できないファイルがあれば失敗にする"],
#   "引数": {"root": "リポジトリのルート", "changed": "変更されたC++ファイル", "tool": "clang-tidyの実行名", "build_dir": "構成済みのビルドディレクトリ"},
#   "戻り値": {"exit_code": "成功は0、解析の失敗や解析漏れは非0、compile_commands.jsonが無ければ2"}
# }
def run_lint(root: Path, changed: list[str], tool: str, build_dir: Path) -> int:
    database_path = build_dir / "compile_commands.json"
    if not database_path.is_file():
        print(f"{database_path} がありません。Ninja か Makefile のジェネレータで構成してください", file=sys.stderr)
        return 2
    database = json.loads(database_path.read_text(encoding="utf-8"))
    units, uncovered = select_lint_targets(root, changed, database)

    code = 0
    if units:
        command = [tool, "-p", str(build_dir)]
        names = [re.escape(Path(path).name) for path in changed if path.endswith(HEADER_SUFFIXES)]
        if names:
            # 変更したヘッダーの指摘も表示する。
            command.append(f"--header-filter=(^|/)({'|'.join(names)})$")
        code = subprocess.run([*command, *units], cwd=root).returncode
    for path in uncovered:
        print(f"解析できません（このビルド構成の翻訳単位に含まれません）: {path}", file=sys.stderr)
    return code or (1 if uncovered else 0)


# {
#   "責務": {"main": "指定されたモードの品質検査を変更ファイルへ実行する"},
#   "処理": ["引数を解析する", "変更ファイルを列挙する", "整形検査・整形・静的解析のいずれかを実行する"],
#   "引数": {"argv": "コマンドライン引数（プログラム名を除く）"},
#   "戻り値": {"exit_code": "成功は0、違反や解析漏れは非0、gitやツールが使えなければ2"}
# }
def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("format-check", "format", "lint"))
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--base", default="origin/main")
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--clang-format", default="clang-format")
    parser.add_argument("--clang-tidy", default="clang-tidy")
    options = parser.parse_args(argv)
    root = options.root.resolve()

    try:
        changed = changed_files(root, options.base)
        if not changed:
            print("変更された C++ ファイルはありません")
            return 0
        if options.mode == "lint":
            return run_lint(root, changed, options.clang_tidy, options.build_dir.resolve())
        return run_format(root, changed, options.clang_format, options.mode == "format")
    except subprocess.CalledProcessError as error:
        print(f"git が失敗しました: {error.stderr!r}", file=sys.stderr)
        return 2
    except FileNotFoundError as error:
        print(f"実行できません: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
