"""`gh api`（REST の取得だけ）で PR の状態を集め、pr_backlog_triage.py の入力を書く。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path


# {
#   "責務": "gh api で1つの REST 経路を GET し、JSON を返す",
#   "引数": "path: repos/ から始まる経路",
#   "戻り値": "value: 応答の JSON",
#   "副作用": "gh を起動して GitHub を読み取る",
#   "エラー": "gh が失敗した時は subprocess.CalledProcessError"
# }
def gh_get(path: str) -> object:
    done = subprocess.run(["gh", "api", path], check=True, capture_output=True, text=True, encoding="utf-8")
    return json.loads(done.stdout)


# {
#   "責務": "一覧の経路を100件ずつ最後まで読む",
#   "引数": "path: 問い合わせ付きの経路、get: 取得関数",
#   "戻り値": "items: 全ページの要素"
# }
def get_all(path: str, get: Callable[[str], object]) -> list[dict]:
    items: list[dict] = []
    page = 1
    while True:
        batch = get(f"{path}&per_page=100&page={page}")
        items.extend(batch)
        if len(batch) < 100:
            return items
        page += 1


# {
#   "責務": "オープンPRの詳細と head の検査結果、指定された取り込み済みPRを集める",
#   "引数": "repo: OWNER/REPO、merged_numbers: CI を確かめる取り込み済みPR番号、get: 取得関数",
#   "戻り値": "data: pulls・check_runs・merged を持つ辞書",
#   "エラー": "検査結果が100件を超えて欠ける時、指定番号が未マージの時は ValueError"
# }
def collect(repo: str, merged_numbers: list[int], get: Callable[[str], object] = gh_get) -> dict:
    data: dict = {"pulls": [], "check_runs": {}, "merged": []}
    open_numbers = [item["number"] for item in get_all(f"repos/{repo}/pulls?state=open", get)]
    for number in open_numbers + merged_numbers:
        detail = get(f"repos/{repo}/pulls/{number}")
        if number in merged_numbers:
            if not detail.get("merged"):
                raise ValueError(f"#{number} は取り込み済みではありません")
            data["merged"].append(detail)
        else:
            data["pulls"].append(detail)
        checks = get(f"repos/{repo}/commits/{detail['head']['sha']}/check-runs?per_page=100")
        if checks["total_count"] > len(checks["check_runs"]):
            raise ValueError(f"#{number} の検査結果が100件を超えています")
        data["check_runs"][str(number)] = checks["check_runs"]
    return data


# {
#   "責務": "収集結果をファイルに書く",
#   "引数": "argv: コマンドライン引数",
#   "戻り値": "exit_code: 成功時0、取得や書き込みに失敗した時1",
#   "副作用": "GitHub を読み取り、--output のファイルを書く"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="PR の状態を gh api で集める（読み取りのみ）")
    parser.add_argument("--repo", required=True, help="OWNER/REPO")
    parser.add_argument("--output", required=True, help="書き込み先の JSON")
    parser.add_argument("--merged", type=int, nargs="*", default=[], help="CI を確かめる取り込み済みPR番号")
    args = parser.parse_args(argv)
    try:
        data = collect(args.repo, args.merged)
        Path(args.output).write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print(f"PR backlog collect: 収集できません: {error}", file=sys.stderr)
        return 1
    print(f"オープン {len(data['pulls'])} 件、取り込み済み {len(data['merged'])} 件を書きました")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
