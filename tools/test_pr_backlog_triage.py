"""pr_backlog_triage.py と pr_backlog_collect.py の単体テスト（ネットワークを使わない）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import pr_backlog_collect as collector  # noqa: E402
import pr_backlog_triage as triage  # noqa: E402

NOW = datetime(2026, 12, 28, 12, tzinfo=timezone.utc)
OK = [{"name": "build", "status": "completed", "conclusion": "success"}]
NG = [{"name": "build", "status": "completed", "conclusion": "failure"}]


# {
#   "責務": "pulls/{n} の応答を最小限の項目で作る",
#   "引数": "number: PR番号、title: 件名、extra: 上書きする項目",
#   "戻り値": "item: 応答と同じ形の辞書"
# }
def pull(number: int, title: str = "", **extra: object) -> dict:
    item = {"number": number, "title": title or f"PR {number}", "state": "open", "draft": False,
            "base": {"ref": "main"}, "head": {"ref": f"b{number}", "sha": f"s{number}"},
            "updated_at": "2026-12-28T00:00:00Z", "body": "", "mergeable": True, "mergeable_state": "clean"}
    item.update(extra)
    return item


class TriageTest(unittest.TestCase):
    # {
    #   "責務": "PRと検査結果の組から報告を作り、番号ごとの行を返す",
    #   "引数": "self: テストケース、pairs: (PR, check_run一覧) の一覧",
    #   "戻り値": "rows: 番号から行への対応"
    # }
    def rows(self, pairs: list[tuple[dict, list[dict]]]) -> dict[int, dict]:
        data = {"pulls": [p for p, _ in pairs], "check_runs": {str(p["number"]): r for p, r in pairs}}
        return {row["番号"]: row for row in triage.build_triage(data, NOW)["行"]}

    # {
    #   "責務": "状態ごとの区分が規則どおりになることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_categories(self) -> None:
        running = [{"name": "t", "status": "in_progress", "conclusion": None, "started_at": "2026-12-28T11:00:00Z"}]
        stuck = [{**running[0], "started_at": "2026-12-28T06:00:00Z"}]
        skipped = [{"name": "t", "status": "completed", "conclusion": "skipped"}]
        rows = self.rows([
            (pull(1), OK),
            (pull(2, mergeable=False, mergeable_state="dirty"), NG),
            (pull(3, mergeable_state="unstable"), NG),
            (pull(4, draft=True), OK),
            (pull(5), running),
            (pull(6), stuck),
            (pull(7), skipped),
            (pull(8, mergeable=None, mergeable_state="unknown"), OK),
            (pull(9, mergeable_state="blocked"), OK),
            (pull(10, body="依存: #1"), OK),
        ])
        expected = {1: "マージ候補", 2: "競合・追従", 3: "修正"}
        for number, row in rows.items():
            self.assertEqual(row["区分"], expected.get(number, "処理不能"), number)
        self.assertIn("6時間", rows[6]["理由"])
        self.assertIn("実行中", rows[5]["理由"])
        self.assertIn("#1", rows[10]["理由"])

    # {
    #   "責務": "同じ Issue を対象にするPRはマージ候補にせず、失敗した検査を件数にすることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_duplicates_and_failure_counts(self) -> None:
        data = {"pulls": [pull(1, "#50 a"), pull(2, body="Closes #50"), pull(3)],
                "check_runs": {"1": OK, "2": OK, "3": NG}}
        report = triage.build_triage(data, NOW)
        self.assertEqual(report["区分別件数"]["重複確認"], 2)
        self.assertEqual(report["区分別件数"]["マージ候補"], 0)
        self.assertEqual(report["失敗した検査ごとの件数"], {"build": 1})
        self.assertIn("| #3 | 修正 |", triage.to_markdown(report))

    # {
    #   "責務": "収集が詳細と検査結果を揃え、CI未確認の取り込み済みPRが報告されることを確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_collect_and_merged_verification(self) -> None:
        responses = {
            "repos/o/r/pulls?state=open&per_page=100&page=1": [{"number": 1}],
            "repos/o/r/pulls/1": pull(1),
            "repos/o/r/pulls/2": pull(2, state="closed", merged=True),
            "repos/o/r/commits/s1/check-runs?per_page=100": {"total_count": 1, "check_runs": OK},
            "repos/o/r/commits/s2/check-runs?per_page=100": {"total_count": 1, "check_runs": NG},
        }
        data = collector.collect("o/r", [2], responses.__getitem__)
        report = triage.build_triage(data, NOW)
        self.assertEqual(report["オープンPR件数"], 1)
        self.assertEqual(report["CIを確認できない取り込み済みPR"], [{"番号": 2, "CI": "失敗", "検査名": ["build"]}])
        responses["repos/o/r/commits/s1/check-runs?per_page=100"]["total_count"] = 101
        with self.assertRaises(ValueError):
            collector.collect("o/r", [], responses.__getitem__)

    # {
    #   "責務": "CLI の終了コード（成功0、検査結果の欠落1）を確かめる",
    #   "引数": "self: テストケース",
    #   "戻り値": "なし"
    # }
    def test_main_exit_codes(self) -> None:
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parent) as tmp:
            path = Path(tmp) / "state.json"
            path.write_text(json.dumps({"pulls": [pull(1)], "check_runs": {"1": OK}}), encoding="utf-8")
            self.assertEqual(triage.main(["--input", str(path), "--markdown"]), 0)
            path.write_text(json.dumps({"pulls": [pull(1)], "check_runs": {}}), encoding="utf-8")
            self.assertEqual(triage.main(["--input", str(path)]), 1)


if __name__ == "__main__":
    unittest.main()
