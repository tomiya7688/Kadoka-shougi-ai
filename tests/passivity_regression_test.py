"""Over-Defense / Passivity 回帰の純粋判定 v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "passivity_regression"))

import passivity_regression as pr  # noqa: E402


# {
#   "責務": {"PassivityRegressionTest": "守り・攻めの割合の集計と回帰判定の値と不正入力の拒否を確かめる"},
#   "処理": ["手計算の割合と比べる", "境界値と回帰しない場合を確かめる", "件数 0・範囲外・不正な閾値を拒否する"],
#   "補足": ["期待値は手の役割の列を手で数えて書く"]
# }
class PassivityRegressionTest(unittest.TestCase):
    # {
    #   "責務": {"_moves": "役割ごとの件数から手の役割の列を作る"},
    #   "処理": ["守り・攻め・その他の順に並べる"],
    #   "引数": {"defense": "守りの手の件数", "attack": "攻めの手の件数", "other": "その他の手の件数"},
    #   "戻り値": "手の役割の list",
    #   "補足": ["列の順序は集計に影響しない"]
    # }
    @staticmethod
    def _moves(defense: int, attack: int, other: int) -> list[str]:
        return ["defense"] * defense + ["attack"] * attack + ["other"] * other

    def test_summary_counts_and_rates(self) -> None:
        # 守り 3、攻め 2、その他 5 の計 10 手
        s = pr.summarize_roles(self._moves(3, 2, 5))
        self.assertEqual(s["n_moves"], 10)
        self.assertEqual(s["defense_moves"], 3)
        self.assertEqual(s["attack_moves"], 2)
        self.assertEqual(s["other_moves"], 5)
        self.assertAlmostEqual(s["defense_rate"], 0.3)
        self.assertAlmostEqual(s["attack_rate"], 0.2)

    def test_empty_list_is_rejected(self) -> None:
        # 件数 0 は割合が定まらないので拒否する
        with self.assertRaises(ValueError):
            pr.summarize_roles([])

    def test_invalid_container_and_roles_are_rejected(self) -> None:
        # list 以外、範囲外の役割、文字列以外の要素を拒否する
        with self.assertRaises(ValueError):
            pr.summarize_roles(("defense",))  # type: ignore[arg-type]
        with self.assertRaises(ValueError):
            pr.summarize_roles(["defense", "unknown"])
        with self.assertRaises(ValueError):
            pr.summarize_roles(["attack", 1])  # type: ignore[list-item]

    def test_threshold_is_required_and_validated(self) -> None:
        cur = self._moves(1, 1, 1)
        base = self._moves(1, 1, 1)
        # 閾値を省くと既定値なしのため TypeError になる
        with self.assertRaises(TypeError):
            pr.judge_over_defense_regression(cur, base)  # type: ignore[call-arg]
        # bool、nan、範囲外の閾値を拒否する
        for bad in (True, float("nan"), float("inf"), -0.1, 1.5, "0.1"):
            with self.assertRaises(ValueError):
                pr.judge_over_defense_regression(cur, base, threshold=bad)  # type: ignore[arg-type]
        # 0 と 1 は境界として許す
        pr.judge_over_defense_regression(cur, base, threshold=0)
        pr.judge_over_defense_regression(cur, base, threshold=1)

    def test_over_defense_regression_detected(self) -> None:
        # 基準は守り 2/10、現在は守り 5/10（差 0.3）。閾値 0.2 を超えるので過剰防御の回帰
        base = self._moves(2, 4, 4)
        cur = self._moves(5, 4, 1)
        v = pr.judge_over_defense_regression(cur, base, threshold=0.2)
        self.assertAlmostEqual(v["defense_rate_diff"], 0.3)
        self.assertTrue(v["over_defense_regressed"])
        self.assertFalse(v["passivity_regressed"])
        self.assertTrue(v["regressed"])

    def test_passivity_regression_detected(self) -> None:
        # 基準は攻め 4/10、現在は攻め 1/10（減少 0.3）。守りは同じ 2/10
        base = self._moves(2, 4, 4)
        cur = self._moves(2, 1, 7)
        v = pr.judge_over_defense_regression(cur, base, threshold=0.2)
        self.assertAlmostEqual(v["attack_rate_drop"], 0.3)
        self.assertFalse(v["over_defense_regressed"])
        self.assertTrue(v["passivity_regressed"])
        self.assertTrue(v["regressed"])

    def test_boundary_equal_to_threshold_is_not_regression(self) -> None:
        # 差がちょうど閾値なら回帰としない（守り 0.5 - 0.2 = 0.3、閾値 0.3）
        base = self._moves(2, 4, 4)
        cur = self._moves(5, 4, 1)
        v = pr.judge_over_defense_regression(cur, base, threshold=0.3)
        self.assertFalse(v["over_defense_regressed"])
        self.assertFalse(v["regressed"])

    def test_same_ratio_with_long_game_is_not_penalized(self) -> None:
        # 手数が長くても割合が同じなら回帰としない（長期戦そのものは罰しない）
        base = self._moves(2, 4, 4)
        cur = self._moves(20, 40, 40)
        v = pr.judge_over_defense_regression(cur, base, threshold=0.0)
        self.assertEqual(v["current"]["n_moves"], 100)
        self.assertFalse(v["regressed"])

    def test_attack_increase_and_defense_decrease_are_not_regression(self) -> None:
        # 攻めが増え守りが減る変化は回帰ではない
        base = self._moves(5, 2, 3)
        cur = self._moves(1, 6, 3)
        v = pr.judge_over_defense_regression(cur, base, threshold=0.0)
        self.assertFalse(v["regressed"])


if __name__ == "__main__":
    unittest.main()
