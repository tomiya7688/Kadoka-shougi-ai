"""pr_backlog_order.py の単体テスト（ネットワークを使わない）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import pr_backlog_order as order  # noqa: E402

NOW = datetime(2026, 12, 20, tzinfo=timezone.utc)


# {
#   "責務": "REST の pulls 応答の要素を、テスト用に最小限の項目で作る",
#   "引数": "number: PR番号、base: 基底、head: 作業ブランチ、body: 本文、days_idle: 最終更新からの日数、draft: Draft かどうか",
#   "戻り値": "item: pulls 応答と同じ形の辞書"
# }
def pull(number: int, base: str, head: str, body: str = "", days_idle: int = 0, draft: bool = False) -> dict:
    updated = NOW - timedelta(days=days_idle)
    return {
        "number": number,
        "title": f"PR {number}",
        "state": "open",
        "draft": draft,
        "base": {"ref": base},
        "head": {"ref": head},
        "updated_at": updated.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "body": body,
    }


class OrderTest(unittest.TestCase):
    # {
    #   "責務": "積み上げ（基底が別PRの作業ブランチ）の依存が、依存先を先にした順序になることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_stacked_prs_come_after_their_base(self) -> None:
        prs = order.parse_pull_requests([
            pull(10, "feature-b", "feature-c"),
            pull(11, "main", "feature-b"),
            pull(12, "main", "other"),
        ])
        report = order.build_report(prs, NOW)
        numbers = [row["番号"] for row in report["依存順"]]
        self.assertEqual(numbers, [11, 10, 12])
        row_10 = next(row for row in report["依存順"] if row["番号"] == 10)
        self.assertEqual(row_10["依存先"], [11])
        self.assertEqual(row_10["段"], 1)
        self.assertIn("依存待ち", row_10["ラベル"])

    # {
    #   "責務": "本文の「依存: #番号」が、オープンPRの番号の時だけ依存として扱われることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_explicit_dependency_in_body_counts_only_open_prs(self) -> None:
        prs = order.parse_pull_requests([
            pull(20, "main", "a", body="依存: #21\ndepends on #999"),
            pull(21, "main", "b"),
        ])
        deps = order.dependencies(prs)
        self.assertEqual(deps[20], {21})
        self.assertEqual(deps[21], set())

    # {
    #   "責務": "依存が互いに循環するPRを、順序から外して blocked に入れることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_cycle_is_reported_as_blocked(self) -> None:
        prs = order.parse_pull_requests([
            pull(30, "b31", "b30"),
            pull(31, "b30", "b31"),
            pull(32, "main", "free"),
        ])
        report = order.build_report(prs, NOW)
        self.assertEqual([row["番号"] for row in report["依存順"]], [32])
        self.assertEqual([row["番号"] for row in report["循環で止まったPR"]], [30, 31])

    # {
    #   "責務": "基底が共有先でも作業ブランチでもない積み上げPRに「基底なし」を付けることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_unresolved_base_is_flagged(self) -> None:
        prs = order.parse_pull_requests([pull(40, "deleted-branch", "x")])
        report = order.build_report(prs, NOW)
        self.assertEqual(report["基底なしのPR"], [40])
        self.assertIn("基底なし", report["依存順"][0]["ラベル"])

    # {
    #   "責務": "最終更新が基準日数以上前のPRに「滞留」と Draft を付け、閾値未満は付けないことを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_stale_and_draft_labels(self) -> None:
        prs = order.parse_pull_requests([
            pull(50, "main", "a", days_idle=order.STALE_DAYS, draft=True),
            pull(51, "main", "b", days_idle=order.STALE_DAYS - 1),
        ])
        report = order.build_report(prs, NOW)
        rows = {row["番号"]: row for row in report["依存順"]}
        self.assertEqual(rows[50]["未更新日数"], order.STALE_DAYS)
        self.assertIn("滞留", rows[50]["ラベル"])
        self.assertIn("Draft", rows[50]["ラベル"])
        self.assertEqual(rows[51]["ラベル"], ["依存なし"])

    # {
    #   "責務": "ページ分割で連結された複数の JSON 配列を、1つの一覧として読めることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_concatenated_pages_are_merged(self) -> None:
        text = json.dumps([pull(60, "main", "a")]) + "\n" + json.dumps([pull(61, "main", "b")])
        items = order.read_json_arrays(text)
        self.assertEqual([item["number"] for item in items], [60, 61])

    # {
    #   "責務": "閉じたPRは一覧に入らず、同じ入力からは同じ順序が出ることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_closed_prs_are_ignored_and_output_is_deterministic(self) -> None:
        closed = pull(70, "main", "c")
        closed["state"] = "closed"
        raw = [pull(72, "main", "x"), closed, pull(71, "main", "y")]
        first = order.build_report(order.parse_pull_requests(raw), NOW)
        second = order.build_report(order.parse_pull_requests(list(reversed(raw))), NOW)
        self.assertEqual(first, second)
        self.assertEqual(first["オープンPR件数"], 2)
        self.assertEqual([row["番号"] for row in first["依存順"]], [71, 72])

    # {
    #   "責務": "CLI が入力ファイルから JSON を出力し、入力が不正な時は終了コード1を返すことを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_main_exit_codes(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "pulls.json"
            good.write_text(json.dumps([pull(80, "main", "a")]), encoding="utf-8")
            bad = Path(tmp) / "bad.json"
            bad.write_text("{}", encoding="utf-8")
            self.assertEqual(order.main(["--input", str(good), "--now", "2026-12-20T00:00:00Z"]), 0)
            self.assertEqual(order.main(["--input", str(bad)]), 1)
            self.assertEqual(order.main(["--input", str(Path(tmp) / "missing.json")]), 1)


if __name__ == "__main__":
    unittest.main()
