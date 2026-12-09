"""次に進める作業の候補を、優先度の順に並べて表示する。

候補は3つの種類に分ける。
- Issue: 公開の未完了Issueを、優先度（P0→P1→P2）と番号の順に並べる。
- 既存部分の改良: 状態が「一部実装」「実装中」「未実装」の設計書。
- 新規設計: 状態が「v1 仕様」などで、実装の有無を確かめていない設計書。
"""

from __future__ import annotations

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REPO = "tomiya7688/kadoka-shougi-ai"
PARTIAL_WORDS = ("一部実装", "実装中", "未実装")
DESIGN_ONLY_WORDS = ("v1 仕様", "仕様")
STATUS_PATTERN = re.compile(r"^- 状態:\s*(.+)$")
PRIORITY_ORDER = {"P0": 0, "P1": 1, "P2": 2}
PRIORITY_IN_TITLE = re.compile(r"\[(P[012])\]")
TARGET_CHANGED_LINES = 5000


# {
#   責務: [fetch_open_issues: GitHub REST で公開の未完了Issueを取得する]
#   戻り値: [issues: Issue番号、件名、優先度の一覧。取得できない時は空]
# }
def fetch_open_issues() -> list[dict[str, object]]:
    # 100件ずつページを送り、取得できた全件を使う（100件を超えると候補が欠けるため）。
    raw_items: list[dict[str, object]] = []
    page = 1
    while True:
        result = subprocess.run(
            ["gh", "api", f"repos/{REPO}/issues?state=open&per_page=100&page={page}"],
            capture_output=True,
            text=True,
        )
        if result.returncode != 0:
            return []
        batch = json.loads(result.stdout)
        raw_items.extend(batch)
        if len(batch) < 100:
            break
        page += 1
    issues = []
    for item in raw_items:
        if "pull_request" in item:
            continue
        labels = [label["name"] for label in item.get("labels", [])]
        # 優先度はラベルか、件名の先頭の [P0] などから読む。どちらも無ければ P2 とする。
        title_match = PRIORITY_IN_TITLE.search(item["title"])
        priority = next((name for name in labels if name in PRIORITY_ORDER), None)
        if priority is None:
            priority = title_match.group(1) if title_match else "P2"
        issues.append({"number": item["number"], "title": item["title"], "priority": priority})
    return sorted(issues, key=lambda issue: (PRIORITY_ORDER[str(issue["priority"])], int(issue["number"])))


# {
#   責務: [doc_statuses: 設計書の冒頭にある状態の行を集める]
#   戻り値: [statuses: (パス, 状態) の一覧]
# }
def doc_statuses() -> list[tuple[str, str]]:
    found = []
    for path in sorted((ROOT / "doc").rglob("*.md")):
        for line in path.read_text(encoding="utf-8").splitlines()[:12]:
            match = STATUS_PATTERN.match(line)
            if match:
                found.append((str(path.relative_to(ROOT)), match.group(1).strip()))
                break
    return found


# {
#   責務: [render: 候補を種類ごとに、読みやすい行で表示する]
#   引数: [issues: Issue一覧] [statuses: 設計書の状態一覧] [limit: 種類ごとの表示件数]
#   戻り値: [text: 表示する文字列]
# }
def render(issues: list[dict[str, object]], statuses: list[tuple[str, str]], limit: int) -> str:
    lines = ["## Issue（優先度順）"]
    if not issues:
        lines.append("取得できませんでした（gh api が使えない、または未完了Issueが無い）")
    for issue in issues[:limit]:
        lines.append(f"- [{issue['priority']}] #{issue['number']} {issue['title']}")
    lines.append(f"（未完了Issueは全{len(issues)}件）")

    lines.append("")
    lines.append("## 既存部分の改良（部分実装の設計書）")
    partial = [(path, status) for path, status in statuses if any(word in status for word in PARTIAL_WORDS)]
    for path, status in partial[:limit]:
        lines.append(f"- {path}: {status}")
    if not partial:
        lines.append("- 無し")

    lines.append("")
    lines.append("## 新規設計の候補（実装の有無を確かめる設計書）")
    design = [
        (path, status)
        for path, status in statuses
        if any(word in status for word in DESIGN_ONLY_WORDS) and not any(word in status for word in PARTIAL_WORDS)
    ]
    for path, status in design[:limit]:
        lines.append(f"- {path}: {status}")
    if not design:
        lines.append("- 無し")
    return "\n".join(lines)


# {
#   責務: [unit_progress: 作業単位の基点からの累計変更行数を数え、目安に届いたかを表示する]
#   引数: [since: 作業単位の開始時点のコミット]
#   戻り値: [reached: 目安（5000行）に届いていれば True]
# }
def unit_progress(since: str) -> bool:
    out = subprocess.run(
        ["git", "diff", "--numstat", f"{since}...HEAD", "--"],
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
    reached = total >= TARGET_CHANGED_LINES
    state = "届いた（完了して報告へ）" if reached else "未達（次の候補へ進む。ここで止まらない）"
    print(f"## 作業単位の累計: {total} 行 / 目安 {TARGET_CHANGED_LINES} 行 → {state}")
    return reached


# {
#   責務: [main: 次の作業候補を表示する。--since 指定時は累計の進み具合も表示する]
#   引数: [argv: 任意の表示件数（省略時 15）、または --since <コミット>]
#   戻り値: [exit_code: --since 指定時は目安に届いたら0、未達なら1。未指定は0]
# }
def main(argv: list[str]) -> int:
    if len(argv) == 2 and argv[0] == "--since":
        return 0 if unit_progress(argv[1]) else 1
    limit = int(argv[0]) if argv else 15
    print(render(fetch_open_issues(), doc_statuses(), limit))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
