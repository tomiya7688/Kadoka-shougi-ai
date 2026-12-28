#!/usr/bin/env python3
# {
#   "責務": "clang-tidy の指摘を基準ファイルと比較し、増加と基準の古さを失敗にする",
#   "処理": ["compile_commands.json の全 .cpp を並列に検査する", "ファイルと検査名ごとの件数を基準と比較する"],
#   "引数": "--build-dir・--baseline・--clang-tidy・--jobs・--update（--help を参照）",
#   "戻り値": "終了コード。一致は0、指摘の増減は1、検査を実行できない場合は2"
# }
"""clang-tidy の指摘が基準から増えていないかを検査します。"""

import argparse
import collections
import concurrent.futures
import json
import os
import re
import subprocess
import sys

SOURCE_DIRS = "ai_package|engine|protocol|runtime|tools|tests"
DIAGNOSTIC = re.compile(
    r"^(?P<path>[^:\n]+):(?P<line>\d+):(?P<column>\d+): (?:warning|error): .*\[(?P<check>[^\],]+)[^\]]*\]$"
)
ENTRY = re.compile(r"^(\S+) (\S+) (\d+) # #\d+$")
VERSION = re.compile(r"^# clang-tidy major: (\d+)$")
ISSUE = "#76"


# {
#   "責務": "検査を実行できない状態を表す例外",
#   "処理": "メッセージを保持する"
# }
class GateError(Exception):
    pass


# {
#   "責務": "clang-tidy の出力から指摘を取り出す",
#   "処理": "指摘行を解析し、パスをリポジトリ相対にする",
#   "引数": {"output": "clang-tidy の標準出力", "root": "リポジトリの絶対パス"},
#   "戻り値": "(パス, 行, 列, 検査名) の集合"
# }
def parse_diagnostics(output, root):
    found = set()
    for line in output.splitlines():
        match = DIAGNOSTIC.match(line)
        if match:
            path = os.path.relpath(os.path.normpath(match["path"]), root)
            found.add((path, int(match["line"]), int(match["column"]), match["check"]))
    return found


# {
#   "責務": "重複を除いた指摘を数える",
#   "処理": "ファイルと検査名の組ごとに件数を数える",
#   "引数": {"diagnostics": "(パス, 行, 列, 検査名) の集合"},
#   "戻り値": "(パス, 検査名) から件数への辞書"
# }
def count_findings(diagnostics):
    return dict(collections.Counter((path, check) for path, _, _, check in diagnostics))


# {
#   "責務": "現在の件数と基準を比較する",
#   "処理": "増えた組と減った組を分ける",
#   "引数": {"current": "現在の件数", "baseline": "基準の件数"},
#   "戻り値": "(増加, 減少)。各要素は (キー, 基準件数, 現在件数)"
# }
def compare(current, baseline):
    increased = []
    decreased = []
    for key in sorted(set(current) | set(baseline)):
        old, new = baseline.get(key, 0), current.get(key, 0)
        if new > old:
            increased.append((key, old, new))
        elif new < old:
            decreased.append((key, old, new))
    return increased, decreased


# {
#   "責務": "基準ファイルを読み込む",
#   "処理": "版の行と指摘の行を解析し、形式が違う行と Issue 番号の無い行を拒否する",
#   "引数": {"path": "基準ファイル"},
#   "戻り値": "(clang-tidy の主版番号, 件数の辞書)"
# }
def load_baseline(path):
    major = None
    entries = {}
    with open(path, encoding="utf-8") as stream:
        for line in stream.read().splitlines():
            version = VERSION.match(line)
            if version:
                major = int(version[1])
            if not line or line.startswith("#"):
                continue
            match = ENTRY.match(line)
            if not match:
                raise GateError(f"基準ファイルの行の形式が違います: {line}")
            entries[(match[1], match[2])] = int(match[3])
    if major is None:
        raise GateError("基準ファイルに clang-tidy の版の行がありません")
    return major, entries


# {
#   "責務": "基準ファイルを書き出す",
#   "処理": "件数が1以上の組を、Issue 番号を同じ行に付けて順に書く",
#   "引数": {"path": "出力先", "major": "clang-tidy の主版番号", "entries": "件数の辞書"},
#   "戻り値": "なし"
# }
def save_baseline(path, major, entries):
    with open(path, "w", encoding="utf-8") as stream:
        stream.write("# clang-tidy の既存指摘の基準です。形式は「パス 検査名 件数 # Issue番号」です。\n")
        stream.write("# 更新は tools/clang_tidy_gate.py --update で行います（件数を減らすことだけができます）。\n")
        stream.write(f"# clang-tidy major: {major}\n")
        for (file, check), count in sorted(entries.items()):
            if count > 0:
                stream.write(f"{file} {check} {count} # {ISSUE}\n")


# {
#   "責務": "検査対象の翻訳単位を決める",
#   "処理": "git 管理の .cpp がすべて compile_commands.json にあることを確認する",
#   "引数": {"build_dir": "configure 済みの build ディレクトリ", "root": "リポジトリの絶対パス"},
#   "戻り値": "リポジトリ相対の .cpp の一覧"
# }
def translation_units(build_dir, root):
    with open(os.path.join(build_dir, "compile_commands.json"), encoding="utf-8") as stream:
        compiled = {
            os.path.relpath(os.path.normpath(os.path.join(e["directory"], e["file"])), root)
            for e in json.load(stream)
        }
    tracked = subprocess.run(
        ["git", "ls-files", "-z", "*.cpp"], cwd=root, check=True, capture_output=True, text=True
    ).stdout.split("\0")
    tracked = sorted(path for path in tracked if path)
    missing = [path for path in tracked if path not in compiled]
    if missing:
        raise GateError("compile_commands.json に無い .cpp があります: " + " ".join(missing))
    return tracked


# {
#   "責務": "1つの翻訳単位を検査する",
#   "処理": "全指摘をエラー扱いで実行し、コンパイル失敗と原因不明の異常終了を例外にする",
#   "引数": {"tidy": "clang-tidy の実行名", "build_dir": "build ディレクトリ", "root": "リポジトリ", "unit": "対象"},
#   "戻り値": "指摘の集合"
# }
def check_unit(tidy, build_dir, root, unit):
    result = subprocess.run(
        [
            tidy,
            "-p",
            build_dir,
            "--quiet",
            "--warnings-as-errors=*",
            f"--header-filter=^{re.escape(root)}/({SOURCE_DIRS})/",
            os.path.join(root, unit),
        ],
        capture_output=True,
        text=True,
        errors="replace",
        check=False,
    )
    found = parse_diagnostics(result.stdout, root)
    broken = any(check.startswith("clang-diagnostic-") for *_, check in found)
    if broken or (result.returncode != 0 and not found):
        raise GateError(f"{unit} を検査できません:\n{result.stdout}{result.stderr}")
    return found


# {
#   "責務": "検査全体を実行して結果を表示する",
#   "処理": ["版を確認する", "全翻訳単位を検査する", "基準と比較し、--update なら減少分を反映する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", default="build")
    parser.add_argument("--baseline", default="tools/clang_tidy_baseline.txt")
    parser.add_argument("--clang-tidy", default="clang-tidy")
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--update", action="store_true", help="基準の件数を減らす（無ければ作成する）")
    args = parser.parse_args(argv)
    root = os.getcwd()
    try:
        version = subprocess.run(
            [args.clang_tidy, "--version"], check=True, capture_output=True, text=True
        ).stdout
        major = int(re.search(r"version (\d+)", version)[1])
        baseline = None
        if os.path.exists(args.baseline):
            expected, baseline = load_baseline(args.baseline)
            if expected != major:
                raise GateError(f"clang-tidy の主版が基準と違います: 基準 {expected}、実行 {major}")
        elif not args.update:
            raise GateError(f"基準ファイルがありません: {args.baseline}")
        units = translation_units(args.build_dir, root)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = pool.map(
                lambda unit: check_unit(args.clang_tidy, args.build_dir, root, unit), units
            )
            diagnostics = set().union(*results)
    except (GateError, OSError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 2
    current = count_findings(diagnostics)
    if baseline is None:
        save_baseline(args.baseline, major, current)
        baseline = current
    increased, decreased = compare(current, baseline)
    if args.update and decreased:
        for key, _, new in decreased:
            baseline[key] = new
        save_baseline(args.baseline, major, baseline)
        decreased = []
    for (file, check), old, new in increased:
        print(f"増加: {file} {check} 基準 {old} 現在 {new}")
        for path, line, column, name in sorted(diagnostics):
            if (path, name) == (file, check):
                print(f"  {path}:{line}:{column}")
    for (file, check), old, new in decreased:
        print(f"基準が古い（--update で減らしてください）: {file} {check} 基準 {old} 現在 {new}")
    print(f"翻訳単位 {len(units)}、指摘 {sum(current.values())}（基準内の既存指摘を含む、{ISSUE}）")
    return 1 if increased or decreased else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
