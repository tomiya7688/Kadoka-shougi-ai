"""残りの作業を数える。完了の基準は Issue 本文の未チェック項目（`- [ ]`）が 0 であること。

「候補が無い」と言えるのは、この検査で残りの作業が 0 件（＝アプリに作るものが無い）と示せた時だけ。
未チェック項目を持つ open な非 PR Issue を残作業とし、実行中の担当の Issue は別に示す。
JSON 風コメント:
{
  "責務": { "main": "open Issue の未チェック項目を数え、残りの作業と候補を一覧にする" },
  "引数": { "from_json": "テスト用に Issue 一覧の JSON を読む（省略時は gh api で取得）", "ledger": "実行中の担当の台帳" },
  "戻り値": { "exit": "0=表示できた、1=取得・読込に失敗" },
  "副作用": { "network": "gh api で open Issue を読む（読み取りのみ）" }
}
"""
import json
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = "tomiya7688/Kadoka-shougi-ai"
UNCHECKED = re.compile(r"^\s*[-*]\s*\[ \]", re.MULTILINE)
CHECKED = re.compile(r"^\s*[-*]\s*\[[xX]\]", re.MULTILINE)


def count_items(body: str) -> tuple:
    # {
    #   責務: [count_items: Issue 本文の未チェック項目とチェック済み項目を数える]
    #   引数: [body: Issue 本文]
    #   戻り値: [tuple: (未チェック数, チェック済み数)]
    # }
    return len(UNCHECKED.findall(body or "")), len(CHECKED.findall(body or ""))


def fetch_issues() -> list:
    # {
    #   責務: [fetch_issues: open な非 PR Issue を gh api で読む]
    #   戻り値: [list: 番号・タイトル・本文の辞書の列]
    #   エラー: [RuntimeError: gh api が失敗した時]
    # }
    proc = subprocess.run(
        ["gh", "api", f"repos/{REPO}/issues?state=open&per_page=100", "--paginate"],
        capture_output=True,
        text=True,
        timeout=300,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip())
    raw = json.loads(proc.stdout or "[]")
    return [i for i in raw if "pull_request" not in i]


def classify(issues: list, running_issues: set) -> dict:
    # {
    #   責務: [classify: 残りの作業を、候補・実行中・チェック項目なしに分ける]
    #   処理: [未チェック項目が 1 以上の Issue を残作業とし、実行中の番号は候補から外す]
    #   引数: [issues: Issue の辞書の列] [running_issues: 実行中の Issue 番号の集合]
    #   戻り値: [dict: remaining（残作業の列）、candidates（実行中でない残作業）、running（実行中の残作業）、no_items（項目が無い Issue）]
    # }
    remaining, candidates, running, no_items = [], [], [], []
    for issue in issues:
        number = int(issue["number"])
        unchecked, checked = count_items(issue.get("body") or "")
        row = {"number": number, "title": issue.get("title", ""), "unchecked": unchecked, "checked": checked}
        if unchecked == 0 and checked == 0:
            no_items.append(row)
            continue
        if unchecked == 0:
            continue
        remaining.append(row)
        (running if str(number) in running_issues else candidates).append(row)
    return {"remaining": remaining, "candidates": candidates, "running": running, "no_items": no_items}


def running_from_ledger(path: Path) -> set:
    # {
    #   責務: [running_from_ledger: 台帳で実行中の Issue 番号を集める]
    #   引数: [path: 台帳のパス]
    #   戻り値: [set: 実行中の Issue 番号（文字列）]
    # }
    if not path.exists():
        return set()
    data = json.loads(path.read_text(encoding="utf-8"))
    return {str(a.get("issue")) for a in data.get("agents", []) if a.get("state") == "running"}


def report(result: dict) -> str:
    # {
    #   責務: [report: 残りの作業の判定と候補一覧を日本語の文にする]
    #   処理: [項目の無い Issue は判定不能として先頭に書く。候補が 1 件以上ならそれも必ず書く。0 件と言えるのは両方が空の時だけ]
    #   引数: [result: classify の戻り値]
    #   戻り値: [str: 判定と候補の一覧]
    # }
    lines = []
    if result["no_items"]:
        lines.append(
            f"判定不能: チェック項目の無い Issue が {len(result['no_items'])} 件あります。"
            "これらは完了の根拠にならないため、候補からも 0 件の根拠からも外れています。完了条件を Issue 本文に書いてください。"
        )
    if not result["remaining"] and not result["no_items"]:
        return "残りの作業は 0 件です（未チェック項目が無く、項目の無い Issue も無い）。アプリで作るものは残っていません。"
    if result["remaining"]:
        lines.append(
            f"残りの作業: {len(result['remaining'])} 件（未チェック項目つき）。"
            f"実行中 {len(result['running'])} 件、候補 {len(result['candidates'])} 件。"
        )
        for row in result["candidates"]:
            lines.append(f"  候補 #{row['number']}（未チェック {row['unchecked']}）{row['title'][:60]}")
    return "\n".join(lines)


def main(argv: list) -> int:
    # {
    #   責務: [main: 引数に応じて Issue を読み、残りの作業を表示する]
    #   引数: [argv: コマンドライン引数。--from-json <path> でテスト用の一覧を読む]
    #   戻り値: [int: 0=表示できた、1=取得・読込に失敗]
    # }
    try:
        if "--from-json" in argv:
            issues = json.loads(Path(argv[argv.index("--from-json") + 1]).read_text(encoding="utf-8"))
        else:
            issues = fetch_issues()
        ledger = Path(os.environ.get("CLAUDE_PROJECT_DIR") or Path(__file__).resolve().parent.parent) / ".claude" / "state" / "parallel_slots.json"
        result = classify(issues, running_from_ledger(ledger))
    except (RuntimeError, OSError, ValueError, KeyError, IndexError, subprocess.SubprocessError) as error:
        print(f"残りの作業を数えられませんでした: {error}", file=sys.stderr)
        return 1
    print(report(result))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
