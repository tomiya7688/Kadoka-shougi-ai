"""yuki_loop.py の外部行の割合上限と、ループの 1 周（実 CLI・小規模）を確かめる unittest。"""

from __future__ import annotations

import json
import os
import random
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_loop  # noqa: E402


class LoopTest(unittest.TestCase):
    def test_external_cap(self) -> None:
        own = [f"o{i}" for i in range(70)]
        external = [f"e{i}" for i in range(500)]
        rows = yuki_loop.cap_external_rows(own, external, 0.3, random.Random(1))
        self.assertEqual(sum(1 for r in rows if r.startswith("e")), 30)
        self.assertEqual(len(rows), 100)
        self.assertEqual(yuki_loop.cap_external_rows(own, external, 0.0, random.Random(1)).count("o0"), 1)
        self.assertEqual(len(yuki_loop.cap_external_rows(own, external, 0.0, random.Random(1))), 70)

    def test_cap_rejects_out_of_range(self) -> None:
        with self.assertRaises(yuki_loop.LoopError):
            yuki_loop.cap_external_rows(["a"], [], 1.0, random.Random(1))

    def test_selfplay_round_writes_rows(self) -> None:
        cli = os.environ.get("KADOKA_YUKI_CLI")
        if not cli:
            self.skipTest("KADOKA_YUKI_CLI が未指定です")
        import yuki_nnue
        from yuki_features import FEATURE_COUNT
        from yuki_train_entry import init_network

        with tempfile.TemporaryDirectory() as tmp:
            weights = Path(tmp) / "w.json"
            yuki_nnue.save_network(init_network({"init_seed": 1, "feature_count": FEATURE_COUNT, "hidden_size": 4, "qa": 127, "init_range": 6}), weights)
            out = Path(tmp) / "sp.jsonl"
            count = yuki_loop.selfplay_round(Path(cli), weights, weights, 2, 1, 5, 200, 400, out)
            lines = out.read_text(encoding="utf-8").splitlines()
            self.assertEqual(count, len(lines))
            self.assertGreater(count, 0)
            row = json.loads(lines[0])
            self.assertEqual(set(row["targets"]), {"search_result", "game_result", "old_checkpoint"})


if __name__ == "__main__":
    unittest.main()
