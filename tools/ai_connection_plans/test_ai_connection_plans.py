#!/usr/bin/env python3
"""接続計画（plans.tsv）の件数・識別子・学習プロファイル・生成ページを検査する（Issue #498）。"""

from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "league_learning"))

import ai_connection_plans as plans  # noqa: E402
import learning_profile  # noqa: E402

TOKEN = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*\Z")


# {
#   "責務": {"PlansTest": "接続計画が台帳・Registry の規則・学習プロファイル検査と矛盾しないことを確かめる"},
#   "処理": ["TSV を読み、各性質を検査する"]
# }
class PlansTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "各試験で使う行を読む"},
    #   "処理": ["plans.tsv を読む"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def setUp(self) -> None:
        self.rows = plans.load_plans()

    # {
    #   "責務": {"test_coverage": "番号と family に欠けと重複が無いことを確かめる"},
    #   "処理": ["番号が 1 から 165 の連番か見る", "family が一意な ASCII token か見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_coverage(self) -> None:
        self.assertEqual([r["no"] for r in self.rows], [str(i) for i in range(1, 166)])
        families = [r["family"] for r in self.rows]
        self.assertEqual(len(families), len(set(families)))
        for family in families:
            self.assertRegex(family, TOKEN)

    # {
    #   "責務": {"test_pure_matches_queue": "名前なし59体が台帳の識別子と一致することを確かめる"},
    #   "処理": ["台帳の表の識別子を集める", "計画の 103〜161 行と比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_pure_matches_queue(self) -> None:
        queue = (plans.ROOT / "doc/development/PURE_TECHNIQUE_AI_QUEUE.md").read_text(encoding="utf-8")
        expected = set(re.findall(r"^\|[^`\n]*`(pure_[a-z0-9_]+)`", queue, re.MULTILINE))
        actual = {r["family"] for r in self.rows if 103 <= int(r["no"]) <= 161}
        self.assertEqual(len(actual), 59)
        self.assertEqual(actual, expected)

    # {
    #   "責務": {"test_values": "列の値と再利用先の実在を確かめる"},
    #   "処理": ["列挙値を検査する", "非学習型は指標を持たないことを見る", "tools/ の再利用先が存在するか見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_values(self) -> None:
        for row in self.rows:
            with self.subTest(family=row["family"]):
                self.assertIn(row["cls"], plans.CLASS_NAMES)
                self.assertIn(row["layer"], plans.LAYER_NAMES)
                self.assertIn(row["history"], ("y", "n"))
                self.assertTrue(row["fixture"])
                self.assertEqual(row["learner"] == "none", row["metric"] == "-")
                for path in re.findall(r"tools/[a-z0-9_]+", row["module"]):
                    self.assertTrue((plans.ROOT / path).is_dir(), path)

    # {
    #   "責務": {"test_profiles": "学習型のプロファイルが既存の検査を通ることを確かめる"},
    #   "処理": ["対応済み指標は不備なし", "固有指標は指標の未対応だけが不備になる (N-1)", "非学習型は作らない"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_profiles(self) -> None:
        for row in self.rows:
            with self.subTest(family=row["family"]):
                profile = plans.learning_profile(row)
                if row["learner"] == "none":
                    self.assertIsNone(profile)
                    continue
                reasons = learning_profile.validate_profile(profile)
                if profile["target_metric"] in learning_profile.adoption_gate.METRICS:
                    self.assertEqual(reasons, [])
                else:
                    self.assertEqual(len(reasons), 1)
                    self.assertTrue(reasons[0].startswith("target_metric が未知の指標です"))

    # {
    #   "責務": {"test_document_in_sync": "保存済みのページが TSV と一致することを確かめる"},
    #   "処理": ["--check を実行する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_document_in_sync(self) -> None:
        self.assertEqual(plans.main(["--check"]), 0)


if __name__ == "__main__":
    unittest.main()
