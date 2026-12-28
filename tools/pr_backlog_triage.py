"""オープンPRの全件を処理区分に分け、理由と次の行動を出す（通信なし）。

入力は `tools/pr_backlog_collect.py` が書く JSON である。
`{"pulls": [pulls/{n} の応答], "check_runs": {"<PR番号>": [check_run]}, "merged": [同じ形の取り込み済みPR]}`
区分は主担当が判断するための候補であり、このツールはマージ・close・コメント投稿をしない。
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from datetime import datetime, timedelta, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import pr_backlog_order as order  # noqa: E402

# 実行中の CI を「止まっている」とみなす時間。GitHub Actions のジョブ上限（6時間）を Issue #149 で採用。
STUCK_HOURS = 6
# CI の失敗とみなす conclusion。
FAILED = {"failure", "timed_out", "cancelled", "action_required", "startup_failure", "stale"}
# 件名の「#番号」と本文の「Closes #番号」類を、対象 Issue の参照とする。
TITLE_ISSUE = re.compile(r"#(\d+)")
BODY_ISSUE = re.compile(r"(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)\s*[:：]?\s*#(\d+)", re.IGNORECASE)

MERGEABLE = "マージ候補"
FOLLOW = "競合・追従"
FIX = "修正"
DUPLICATE = "重複確認"
BLOCKED = "処理不能"


# {
#   "責務": "check_run の一覧から CI の状態を1つにまとめる",
#   "引数": "runs: check-runs API の要素、now: 基準時刻（UTC）",
#   "戻り値": "(state, names): state は 失敗/停滞/実行中/成功/未実行、names は失敗・停滞・実行中の検査名",
#   "補足": "失敗を最優先し、skipped と neutral だけの時は未実行とする"
# }
def ci_state(runs: list[dict], now: datetime) -> tuple[str, list[str]]:
    failed = sorted({str(run["name"]) for run in runs if run.get("conclusion") in FAILED})
    if failed:
        return "失敗", failed
    running = [run for run in runs if run.get("status") != "completed"]
    limit = timedelta(hours=STUCK_HOURS)
    stuck = sorted(
        {str(run["name"]) for run in running
         if run.get("started_at") and now - order.parse_time(run["started_at"]) >= limit}
    )
    if stuck:
        return "停滞", stuck
    if running:
        return "実行中", sorted({str(run["name"]) for run in running})
    if any(run.get("conclusion") == "success" for run in runs):
        return "成功", []
    return "未実行", []


# {
#   "責務": "PRが対象にする Issue 番号を件名と本文から取り出す",
#   "引数": "title: 件名、body: 本文、pr_numbers: オープンPRの番号（Issue 参照から除く）",
#   "戻り値": "issues: Issue 番号の集合"
# }
def referenced_issues(title: str, body: str, pr_numbers: set[int]) -> set[int]:
    found = {int(value) for value in TITLE_ISSUE.findall(title) + BODY_ISSUE.findall(body)}
    return found - pr_numbers


# {
#   "責務": "1件のPRの区分・理由・次の行動を、優先順の規則で決める",
#   "引数": "detail: pulls/{n} の応答、ci: ci_state の結果、waits: 依存先の番号、base_missing: 基底なしか、rivals: 同じ Issue を対象にする他のPR番号",
#   "戻り値": "(category, reason, action)",
#   "補足": "競合、CI失敗は重複があっても先に示す。重複があるPRはマージ候補にしない"
# }
def classify(detail: dict, ci: tuple[str, list[str]], waits: list[int], base_missing: bool,
             rivals: list[int]) -> tuple[str, str, str]:
    state, names = ci
    merge_state = detail.get("mergeable_state") or "unknown"
    listed = "、".join(names)
    if base_missing:
        return BLOCKED, "基底ブランチがオープンPRにも main にもありません", "基底を付け替えるか close を判断します"
    if detail.get("mergeable") is False or merge_state in ("dirty", "behind"):
        return FOLLOW, f"main に追従が必要です（{merge_state}）", "main を取り込んで競合を解消し、CI を再実行します"
    if state == "失敗":
        return FIX, f"CI が失敗しています: {listed}", "失敗ログを読んで修正し、CI を再実行します"
    if detail.get("draft"):
        return BLOCKED, "Draft です", "継続・修正・close を判断します"
    if waits:
        numbers = "、".join(f"#{number}" for number in waits)
        return BLOCKED, f"依存先が未マージです: {numbers}", "依存先を先に処理します"
    if state == "停滞":
        return BLOCKED, f"CI が{STUCK_HOURS}時間以上終わりません: {listed}", "該当の実行を取り消して再実行します"
    if state == "実行中":
        return BLOCKED, f"CI が実行中です: {listed}", "CI の完了後に再判定します"
    if state == "未実行":
        return BLOCKED, "成功した CI がありません", "CI を実行します"
    if detail.get("mergeable") is None or merge_state not in ("clean", "has_hooks"):
        return BLOCKED, f"GitHub の判定がマージ可能ではありません（{merge_state}）", "状態を再取得し、必須レビューとステータスを確認します"
    if rivals:
        numbers = "、".join(f"#{number}" for number in rivals)
        return DUPLICATE, f"同じ Issue を対象にするPRがあります: {numbers}", "差分を比べ、残すPRを決めて他は理由付きで close します"
    return MERGEABLE, "CI 成功、競合なし、依存なし", "差分と未解決スレッドを確認してからマージします"


# {
#   "責務": "取り込み済みPRのうち、CI の成功を確認できないものを列挙する",
#   "引数": "merged: 取り込み済みPRの応答、check_runs: 番号ごとの検査結果、now: 基準時刻",
#   "戻り値": "rows: 番号と CI 状態の一覧"
# }
def unverified_merged(merged: list[dict], check_runs: dict, now: datetime) -> list[dict]:
    rows = []
    for item in sorted(merged, key=lambda value: value["number"]):
        state, names = ci_state(check_runs.get(str(item["number"]), []), now)
        if state != "成功":
            rows.append({"番号": item["number"], "CI": state, "検査名": names})
    return rows


# {
#   "責務": "収集した状態から、全オープンPRの区分を依存順に並べた報告を作る",
#   "引数": "data: 収集した JSON、now: 基準時刻（UTC）",
#   "戻り値": "report: 区分別件数、行、失敗した検査ごとの件数、CI を確認できない取り込み済みPR",
#   "エラー": "検査結果の無いPRがある時は KeyError（未収集を成功にも未実行にもしない）"
# }
def build_triage(data: dict, now: datetime) -> dict:
    details = {int(item["number"]): item for item in data["pulls"] if item.get("state", "open") == "open"}
    prs = order.parse_pull_requests(list(details.values()))
    by_number = {pr.number: pr for pr in prs}
    deps = order.dependencies(prs)
    missing = order.unresolved_base(prs)
    ordered, _, cycled = order.order_pull_requests(list(by_number), deps)
    issues = {pr.number: referenced_issues(pr.title, pr.body, set(by_number)) for pr in prs}
    owners: dict[int, set[int]] = {}
    for number, found in issues.items():
        for issue in found:
            owners.setdefault(issue, set()).add(number)
    rows = []
    failures: dict[str, int] = {}
    for number in ordered + cycled:
        ci = ci_state(data["check_runs"][str(number)], now)
        if ci[0] == "失敗":
            for name in ci[1]:
                failures[name] = failures.get(name, 0) + 1
        rivals = sorted(set().union(*(owners[issue] for issue in issues[number])) - {number})
        if number in cycled:
            result = (BLOCKED, "依存が循環しています", "基底か本文の依存を直します")
        else:
            result = classify(details[number], ci, sorted(deps[number]), number in missing, rivals)
        rows.append({"番号": number, "件名": by_number[number].title, "区分": result[0], "CI": ci[0],
                     "理由": result[1], "次の行動": result[2], "重複候補": rivals})
    counts = {name: sum(row["区分"] == name for row in rows)
              for name in (MERGEABLE, FOLLOW, FIX, DUPLICATE, BLOCKED)}
    return {
        "オープンPR件数": len(rows),
        "区分別件数": counts,
        "失敗した検査ごとの件数": dict(sorted(failures.items())),
        "行": rows,
        "CIを確認できない取り込み済みPR": unverified_merged(data.get("merged", []), data["check_runs"], now),
    }


# {
#   "責務": "報告の行を、PRコメントや記録に貼れる Markdown の表にする",
#   "引数": "report: build_triage の結果",
#   "戻り値": "text: 表の文字列（件名の縦線は退避する）"
# }
def to_markdown(report: dict) -> str:
    lines = ["| PR | 区分 | 理由 | 次の行動 |", "| --- | --- | --- | --- |"]
    for row in report["行"]:
        cells = [f"#{row['番号']}", row["区分"], row["理由"], row["次の行動"]]
        lines.append("| " + " | ".join(cell.replace("|", "\\|") for cell in cells) + " |")
    return "\n".join(lines)


# {
#   "責務": "収集済みの JSON を読み、区分の報告を標準出力に書く",
#   "引数": "argv: コマンドライン引数",
#   "戻り値": "exit_code: 成功時0、入力が読めない時1",
#   "副作用": "標準出力に JSON か Markdown を書く"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="オープンPRを処理区分に分ける（ネットワークは使わない）")
    parser.add_argument("--input", required=True, help="pr_backlog_collect.py の出力")
    parser.add_argument("--now", default="", help="基準時刻（ISO 8601、UTC）。省略時は実行時刻")
    parser.add_argument("--markdown", action="store_true", help="表で出力する")
    args = parser.parse_args(argv)
    try:
        data = json.loads(Path(args.input).read_text(encoding="utf-8"))
        now = order.parse_time(args.now) if args.now else datetime.now(timezone.utc)
        report = build_triage(data, now)
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"PR backlog triage: 検査できません: {error!r}", file=sys.stderr)
        return 1
    print(to_markdown(report) if args.markdown else json.dumps(report, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
