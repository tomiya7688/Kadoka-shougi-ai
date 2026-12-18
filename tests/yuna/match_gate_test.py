"""対局 harness の結果からユナの強さゲートを判定する経路の検査（Issue #316）。"""

from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from privileged_distill.leakage import LeakageResult  # noqa: E402
from yuna.match_gate import check_own_league_pair, gate_from_match  # noqa: E402


class MatchGateTest(unittest.TestCase):
    # {
    #   "責務": {"test_gate_from_match_counts_and_lower_bound": "対局記録の勝ち・分け・負けが正しく数えられ、下限でゲートが判定されることを確かめる"},
    #   "処理": ["ユナが a 側の記録を書き、勝ちが多い場合は合格、少ない場合は不合格になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_gate_from_match_counts_and_lower_bound(self):
        ok_leak = [LeakageResult("a", True, "")]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "games.jsonl"
            strong = [{"result": "a_win"}] * 80 + [{"result": "b_win"}] * 15 + [{"result": "draw"}] * 5
            path.write_text("\n".join(json.dumps(g) for g in strong) + "\n", encoding="utf-8")
            result, counts = gate_from_match(path, True, 1.0, 1.0, ok_leak, ["yuna-g1", "yuna-g0"], ["yuna-g1", "yuna-g0"])
            self.assertEqual(counts, {"wins": 80, "draws": 5, "losses": 15})
            self.assertTrue(result.passed)
            self.assertGreater(result.lower_bound, 0.5)
            weak = [{"result": "a_win"}] * 50 + [{"result": "b_win"}] * 50
            path.write_text("\n".join(json.dumps(g) for g in weak) + "\n", encoding="utf-8")
            result, _ = gate_from_match(path, True, 1.0, 1.0, ok_leak, ["yuna-g1", "yuna-g0"], ["yuna-g1", "yuna-g0"])
            self.assertFalse(result.passed)

    # {
    #   "責務": {"test_foreign_engine_rejected": "他個体との対局が判定に入らないことを確かめる"},
    #   "処理": ["リーグの外の名前を含む設定で判定し、拒否されることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_foreign_engine_rejected(self):
        with self.assertRaises(ValueError):
            check_own_league_pair(["yuna-g1", "aobannue"], ["yuna-g1", "yuna-g0"])
        self.assertTrue(check_own_league_pair(["yuna-g1"], ["yuna-g1"]))


if __name__ == "__main__":
    unittest.main()
