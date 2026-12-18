"""learning_loop.py（対局 → 棋譜 → 学習 → 再対局の循環）の計画と部品を検査する unittest。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

import learning_loop as ll  # noqa: E402


# {
#   "責務": {"LoopPlanTests": "循環の対局設定が同一計算量・並列 1・循環ごとの seed 違いになっているかを検査する"},
#   "副作用": "一時ディレクトリへ書く"
# }
class LoopPlanTests(unittest.TestCase):
    def test_generation_uses_current_checkpoint_and_distinct_seeds(self) -> None:
        first = ll.plan_generation("E", "/c/a.json", 4, 0, Path("/w"))
        second = ll.plan_generation("E", "/c/b.json", 4, 1, Path("/w"))
        self.assertEqual(len(first), len(ll.GENERATION_OPPONENTS))
        for (_, config, _), (_, other, _) in zip(first, second):
            self.assertIn("/c/a.json", config["engines"]["a"]["args"])
            self.assertIn("/c/b.json", other["engines"]["a"]["args"])
            self.assertNotEqual(config["match"]["seed"], other["match"]["seed"])
            self.assertEqual(config["match"]["jobs"], 1)

    def test_comparison_has_same_compute_for_both_models(self) -> None:
        name, config, _ = ll.plan_comparison("E", "/c/new.json", "/c/old.json", 10, 0)
        a, b = config["engines"]["a"], config["engines"]["b"]
        self.assertEqual(a["options"]["Depth"], b["options"]["Depth"])
        self.assertEqual(a["options"]["EvalTerms"], b["options"]["EvalTerms"])
        self.assertEqual(a["args"][:-1][:-1], b["args"][:-1][:-1])  # checkpoint 以外の引数が同じ
        self.assertIn("/c/new.json", a["args"])
        self.assertIn("/c/old.json", b["args"])
        self.assertEqual(config["match"]["jobs"], 1)
        self.assertTrue(name.startswith("cycle0_"))

    def test_newest_checkpoint(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            with self.assertRaises(FileNotFoundError):
                ll.newest_checkpoint(directory)
            (directory / "a.json").write_text("{}")
            (directory / "b.json").write_text("{}")
            self.assertIn(ll.newest_checkpoint(directory).name, ("a.json", "b.json"))

    def test_initial_data_exists(self) -> None:
        self.assertGreaterEqual(len(ll.INITIAL_DATA), 2)


if __name__ == "__main__":
    unittest.main()
