"""滞留しているオープンPRの一覧と依存順を、ネットワークに触れずに機械的に出す。

入力は GitHub REST の `pulls` の応答（JSON 配列。ページ分割で複数の配列が連結されたものも可）。
依存の根拠は次の2つだけとする。
- 基底（base）が、別のオープンPRの作業ブランチ（head）と同じ名前である（積み上げPR）。
- 本文に「依存: #番号」または「depends on #番号」があり、その番号がオープンPRである。

出力は依存順（依存先が先）と滞留の事実だけであり、マージ・close・承認の判断は含めない。
"""

from __future__ import annotations

import argparse
import heapq
import json
import re
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path

# 滞留とみなす経過日数。既存に基準がないため、2週間（14日）を Issue #149 で決定。仮の値（#149）
STALE_DAYS = 14
# 既定の共有先ブランチ名。このブランチを基底とするPRは、積み上げ元を持たない。
DEFAULT_BRANCH = "main"
# 本文中の明示的な依存の書き方。「依存: #145」「depends on #145」「Depends-on: #145」を認める。
DEPENDS_PATTERN = re.compile(r"(?:依存|depends[ -]on)\s*[:：]?\s*#(\d+)", re.IGNORECASE)


# {
#   "責務": "PRの判断に必要な項目だけを持つ不変のデータ",
#   "フィールド": "number・title・base・head・draft・updated_at・body",
#   "副作用": "なし",
#   "補足": "updated_at は UTC の aware な datetime として保持する"
# }
@dataclass(frozen=True)
class PullRequest:
    number: int
    title: str
    base: str
    head: str
    draft: bool
    updated_at: datetime
    body: str


# {
#   "責務": "連結された JSON 配列（ページ分割の出力）を1つの配列の要素の列にまとめる",
#   "引数": "text: gh api の標準出力",
#   "戻り値": "items: 全ページの要素の一覧。空白だけの入力は空の一覧",
#   "エラー": "JSON として読めない時は json.JSONDecodeError を送出する"
# }
def read_json_arrays(text: str) -> list[dict]:
    decoder = json.JSONDecoder()
    items: list[dict] = []
    position = 0
    while True:
        while position < len(text) and text[position].isspace():
            position += 1
        if position >= len(text):
            return items
        value, position = decoder.raw_decode(text, position)
        if not isinstance(value, list):
            raise ValueError("入力は JSON 配列である必要があります")
        items.extend(value)


# {
#   "責務": "ISO 8601 の日時文字列を UTC の aware な datetime にする",
#   "引数": "value: GitHub の updated_at（例 2026-12-01T10:00:00Z）",
#   "戻り値": "moment: UTC の日時",
#   "エラー": "形式が不正な時は ValueError を送出する"
# }
def parse_time(value: str) -> datetime:
    moment = datetime.fromisoformat(value.replace("Z", "+00:00"))
    if moment.tzinfo is None:
        raise ValueError(f"時刻に時差がありません: {value}")
    return moment.astimezone(timezone.utc)


# {
#   "責務": "REST の応答要素から、判断に必要なオープンPRだけを取り出す",
#   "引数": "raw: pulls API の要素の一覧（state が open 以外の要素は除く）",
#   "戻り値": "prs: 番号の昇順に並べたPR一覧",
#   "エラー": "必須の項目が無い時は KeyError を送出する"
# }
def parse_pull_requests(raw: list[dict]) -> list[PullRequest]:
    prs = [
        PullRequest(
            number=int(item["number"]),
            title=str(item["title"]),
            base=str(item["base"]["ref"]),
            head=str(item["head"]["ref"]),
            draft=bool(item.get("draft", False)),
            updated_at=parse_time(str(item["updated_at"])),
            body=str(item.get("body") or ""),
        )
        for item in raw
        if item.get("state", "open") == "open"
    ]
    return sorted(prs, key=lambda pr: pr.number)


# {
#   "責務": "各PRが待つべきオープンPRの番号を求める（積み上げと本文の明示の両方）",
#   "引数": "prs: オープンPR一覧、default_branch: 共有先ブランチ名",
#   "戻り値": "deps: PR番号から依存先PR番号の集合への対応",
#   "補足": "自分自身への依存と、オープンでない番号への依存は無視する"
# }
def dependencies(prs: list[PullRequest], default_branch: str = DEFAULT_BRANCH) -> dict[int, set[int]]:
    open_numbers = {pr.number for pr in prs}
    heads: dict[str, list[int]] = {}
    for pr in prs:
        heads.setdefault(pr.head, []).append(pr.number)
    deps: dict[int, set[int]] = {}
    for pr in prs:
        found: set[int] = set()
        if pr.base != default_branch:
            found.update(number for number in heads.get(pr.base, []) if number != pr.number)
        found.update(int(match) for match in DEPENDS_PATTERN.findall(pr.body))
        deps[pr.number] = {number for number in found if number in open_numbers and number != pr.number}
    return deps


# {
#   "責務": "依存先が見つからない積み上げPRを求める（基底が共有先でも、オープンPRの作業ブランチでもない）",
#   "引数": "prs: オープンPR一覧、default_branch: 共有先ブランチ名",
#   "戻り値": "numbers: 基底が解決できないPR番号の集合",
#   "補足": "基底が消えたPRは、基底を修正するか閉じるかの判断が要るため報告する"
# }
def unresolved_base(prs: list[PullRequest], default_branch: str = DEFAULT_BRANCH) -> set[int]:
    heads = {pr.head for pr in prs}
    return {pr.number for pr in prs if pr.base != default_branch and pr.base not in heads}


# {
#   "責務": "依存先を先に並べる順序（同じ段は番号の昇順）と、循環で止まったPRを求める",
#   "引数": "numbers: 対象PR番号の一覧、deps: 依存の対応",
#   "戻り値": "order: 依存順のPR番号、levels: PR番号から段（0始まり）への対応、blocked: 循環に含まれる、または循環に依存するPR番号",
#   "補足": "Kahn法で処理し、同じ段の中では番号の小さい順に出す"
# }
def order_pull_requests(numbers: list[int], deps: dict[int, set[int]]) -> tuple[list[int], dict[int, int], list[int]]:
    remaining = {number: set(deps.get(number, set())) for number in numbers}
    done: set[int] = set()
    order: list[int] = []
    levels: dict[int, int] = {}
    ready = [number for number, waits in remaining.items() if not waits]
    heapq.heapify(ready)
    while ready:
        number = heapq.heappop(ready)
        order.append(number)
        done.add(number)
        levels[number] = max((levels[dep] + 1 for dep in deps.get(number, set()) if dep in levels), default=0)
        for other, waits in remaining.items():
            if number in waits and other not in done:
                waits.discard(number)
                if not waits and other not in ready and other not in done:
                    heapq.heappush(ready, other)
    blocked = sorted(number for number in numbers if number not in done)
    return order, levels, blocked


# {
#   "責務": "オープンPRの一覧から、依存順と滞留の事実を含む報告を組み立てる",
#   "引数": "prs: オープンPR一覧、now: 経過日数を測る基準時刻（UTC）、default_branch: 共有先ブランチ名",
#   "戻り値": "report: 件数、依存順の行、循環で止まった番号を持つ辞書",
#   "副作用": "なし"
# }
def build_report(prs: list[PullRequest], now: datetime, default_branch: str = DEFAULT_BRANCH) -> dict:
    by_number = {pr.number: pr for pr in prs}
    deps = dependencies(prs, default_branch)
    unresolved = unresolved_base(prs, default_branch)
    order, levels, blocked = order_pull_requests([pr.number for pr in prs], deps)
    blocked_set = set(blocked)
    rows = []
    for index, number in enumerate(order, start=1):
        pr = by_number[number]
        idle_days = max((now - pr.updated_at).days, 0)
        labels = []
        if deps[number]:
            labels.append("依存待ち")
        if number in unresolved:
            labels.append("基底なし")
        if pr.draft:
            labels.append("Draft")
        if idle_days >= STALE_DAYS:
            labels.append("滞留")
        rows.append(
            {
                "順番": index,
                "段": levels[number],
                "番号": number,
                "件名": pr.title,
                "基底": pr.base,
                "作業ブランチ": pr.head,
                "依存先": sorted(deps[number]),
                "未更新日数": idle_days,
                "ラベル": labels or ["依存なし"],
            }
        )
    blocked_rows = [
        {"番号": number, "依存先": sorted(deps[number]), "理由": "依存循環または循環に依存"}
        for number in sorted(blocked_set)
    ]
    return {
        "オープンPR件数": len(prs),
        "滞留の基準日数": STALE_DAYS,
        "依存順": rows,
        "循環で止まったPR": blocked_rows,
        "基底なしのPR": sorted(unresolved),
    }


# {
#   "責務": "コマンドラインの入力を読み、依存順の報告を JSON で標準出力に書く",
#   "引数": "argv: コマンドライン引数（省略時は sys.argv）",
#   "戻り値": "exit_code: 成功時0、入力が読めない時1",
#   "副作用": "--input が - の時は標準入力を読み、標準出力へ JSON を書く"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="滞留PRの依存順と滞留の事実を出す（ネットワークは使わない）")
    parser.add_argument("--input", required=True, help="gh api repos/OWNER/REPO/pulls の出力。- は標準入力")
    parser.add_argument("--now", default="", help="基準時刻（ISO 8601、UTC）。省略時は実行時刻")
    parser.add_argument("--default-branch", default=DEFAULT_BRANCH, help="共有先ブランチ名")
    args = parser.parse_args(argv)
    try:
        text = sys.stdin.read() if args.input == "-" else Path(args.input).read_text(encoding="utf-8")
        now = parse_time(args.now) if args.now else datetime.now(timezone.utc)
        prs = parse_pull_requests(read_json_arrays(text))
        report = build_report(prs, now, args.default_branch)
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f"PR backlog order: 検査できません: {error}", file=sys.stderr)
        return 1
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
