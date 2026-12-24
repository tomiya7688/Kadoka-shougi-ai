#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
並列作業の補充表を出す検査・補助ツール。

役割:
  - open な非PR Issue のうち、実行中・完了報告済みでないものを、補充候補として番号順に出す。
  - open な PR の CI 状態（緑・赤・実行中）を一覧にし、マージ候補を出す。
  - 実行中の担当数と目安（16件）・上限（24件）から、今回の起動数を決めて出す。

入力:
  --running FILE   実行中の担当の Issue 番号を1行1件で書いたファイル（主担当が管理する）。
  --done FILE      完了報告を受けた Issue 番号を1行1件で書いたファイル（再投入を防ぐ）。
  --slots N        目安の並列数（既定 16）。

出力:
  標準出力に、候補の表、PR ゲートの表、起動数（目安 - 実行中）を出す。
  候補は枝・commit・main の状態で除外しない（規則 D-66 参照）。

補足:
  - 外部への書き込みは行わない（読み取りのみ、gh api の GET）。
  - 標準ライブラリのみを使う。
"""

import argparse
import json
import subprocess
import sys

# 本リポジトリ。GitHub の owner/name。
# 理由: gh api の対象を固定し、別リポジトリへの誤参照を防ぐため。
REPO = "tomiya7688/Kadoka-shougi-ai"


def run_gh(args):
    # 処理: gh api を呼び、JSON を返す。
    # 引数: args は gh api の後ろに渡す文字列の配列。
    # 戻り値: 解析済みの JSON（配列またはオブジェクト）。
    # エラー: gh が失敗したら RuntimeError。
    proc = subprocess.run(
        ["gh", "api"] + args,
        capture_output=True,
        text=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError("gh api failed: " + proc.stderr.strip()[:300])
    return json.loads(proc.stdout)


def read_numbers(path):
    # 処理: 1行1件の Issue 番号ファイルを読み、整数の集合にする。
    # 引数: path はファイルのパス。空行と # で始まる行は無視する。
    # 戻り値: 整数の集合。
    numbers = set()
    if not path:
        return numbers
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            text = line.strip()
            if text and not text.startswith("#"):
                numbers.add(int(text))
    return numbers


def open_issues():
    # 処理: open な非PR Issue を番号の昇順で返す。
    # 戻り値: (番号, タイトル) の配列。
    items = run_gh(
        ["--paginate", f"repos/{REPO}/issues?state=open&per_page=100"]
    )
    result = []
    for item in items:
        if "pull_request" in item:
            continue
        result.append((item["number"], item["title"]))
    result.sort()
    return result


def open_prs_with_ci():
    # 処理: open な PR ごとに、先頭コミットの CI の結論を集計する。
    # 戻り値: (PR番号, 先頭SHA短縮, CI要約文字列) の配列。
    prs = run_gh(["--paginate", f"repos/{REPO}/pulls?state=open&per_page=100"])
    rows = []
    for pr in prs:
        sha = pr["head"]["sha"]
        runs = run_gh([f"repos/{REPO}/commits/{sha}/check-runs"])
        states = []
        for run in runs.get("check_runs", []):
            conclusion = run.get("conclusion") or run.get("status")
            states.append(f"{run['name']}={conclusion}")
        rows.append((pr["number"], sha[:7], " ".join(states)))
    return rows


def main():
    # 処理: 候補表・PR ゲート表・起動数を標準出力に出す。
    # 引数: コマンドライン引数（上記の説明を参照）。
    # 戻り値: 0（正常）。
    # エラー: gh の失敗時は 1 を返し、理由を標準エラーに出す。
    parser = argparse.ArgumentParser(description="並列作業の補充表")
    parser.add_argument("--running", default="", help="実行中の Issue 番号のファイル")
    parser.add_argument("--done", default="", help="完了報告済みの Issue 番号のファイル")
    parser.add_argument("--slots", type=int, default=16, help="目安の並列数")
    args = parser.parse_args()

    try:
        running = read_numbers(args.running)
        done = read_numbers(args.done)
        issues = open_issues()
        prs = open_prs_with_ci()
    except (RuntimeError, OSError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    candidates = [(n, t) for n, t in issues if n not in running and n not in done]
    print(f"open 非PR Issue: {len(issues)} 件 / 実行中: {len(running)} 件 / 完了報告済み: {len(done)} 件")
    need = max(0, args.slots - len(running))
    print(f"目安 {args.slots} 件、実行中 {len(running)} 件、今回の起動数 {need} 件")
    print("")
    print("## 補充候補（番号順。枝・commit・main の状態では除外しない）")
    for number, title in candidates[: max(need, 1) * 4]:
        print(f"{number}\t{title[:70]}")
    print("")
    print("## PR ゲート（open な PR の先頭コミットの CI）")
    for number, sha, summary in prs:
        print(f"#{number}\t{sha}\t{summary[:300]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
