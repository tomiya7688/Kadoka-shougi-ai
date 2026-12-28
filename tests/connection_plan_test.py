"""全公式AIの接続計画（#498）の検査の試験。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

import check_connection_plan as plan  # noqa: E402


# {
#   "責務": {"ConnectionPlanTest": "実際の接続計画が合格し、壊れた行を検出することを確かめる"}
# }
class ConnectionPlanTest(unittest.TestCase):
    # {
    #   "責務": {"test_repository_plan_passes": "現在の文書が検査に合格することを確かめる"}
    # }
    def test_repository_plan_passes(self) -> None:
        self.assertEqual(plan.main(), 0)

    # {
    #   "責務": {"test_broken_rows_are_reported": "重複・不正 token・未知の指標を不備にすることを確かめる"},
    #   "処理": ["実際の学習行を壊して2行にし、check_rows の結果を調べる"]
    # }
    def test_broken_rows_are_reported(self) -> None:
        text = (plan.DOC / "AI_CONNECTION_PLAN_NAMED.md").read_text(encoding="utf-8")
        row = dict(plan.parse_rows(text)[0], family="`bad token`", metric="unknown")
        errors = "\n".join(plan.check_rows([row, row], row["name"]))
        for expected in ("family が重複", "token ではありません", "未知の指標"):
            self.assertIn(expected, errors)


if __name__ == "__main__":
    unittest.main()
