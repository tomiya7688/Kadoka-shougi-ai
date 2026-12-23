"""retention.py の世代記録・忘却検出・再生量の計算を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from fractions import Fraction
from pathlib import Path

# tools/continual_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "continual_learning"))

import retention  # noqa: E402
from retention import GenerationRecord  # noqa: E402


# {
#   "責務": {"rec": "テスト用に世代記録を作る"},
#   "引数": {"generation": "世代番号", "value": "評価値（勝率）", "games": "局数"},
#   "戻り値": {"record": "GenerationRecord"}
# }
def rec(generation: int, value: Fraction, games: int = 100) -> GenerationRecord:
    return GenerationRecord(generation, value, games)


class GenerationRecordTest(unittest.TestCase):
    # {
    #   "責務": {"test_accepts_fraction_and_int": "正常な値を受け入れ、value を Fraction に揃えることを確かめる"},
    #   "処理": ["Fraction と int の value を作る", "value が Fraction になることを確かめる"]
    # }
    def test_accepts_fraction_and_int(self) -> None:
        self.assertEqual(rec(0, Fraction(3, 5)).value, Fraction(3, 5))
        self.assertIsInstance(rec(1, 1).value, Fraction)

    # {
    #   "責務": {"test_rejects_invalid_fields": "不正な型と範囲を拒否することを確かめる"},
    #   "処理": ["bool・float の value を拒否する", "範囲外の value と負の世代を拒否する", "局数 0 を拒否する"]
    # }
    def test_rejects_invalid_fields(self) -> None:
        with self.assertRaises(TypeError):
            GenerationRecord(0, 0.5, 10)
        with self.assertRaises(TypeError):
            GenerationRecord(0, True, 10)
        with self.assertRaises(ValueError):
            GenerationRecord(0, Fraction(6, 5), 10)
        with self.assertRaises(ValueError):
            GenerationRecord(-1, Fraction(1, 2), 10)
        with self.assertRaises(ValueError):
            GenerationRecord(0, Fraction(1, 2), 0)


class AppendRecordTest(unittest.TestCase):
    # {
    #   "責務": {"test_appends_newer_and_keeps_input": "新しい世代を追加し、元の列を変えないことを確かめる"},
    #   "処理": ["2 件を追加する", "元の列の長さが変わらないことを確かめる"]
    # }
    def test_appends_newer_and_keeps_input(self) -> None:
        first = ()
        first = retention.append_record(first, rec(0, Fraction(1, 2)))
        second = retention.append_record(first, rec(1, Fraction(3, 5)))
        self.assertEqual(len(first), 1)
        self.assertEqual([r.generation for r in second], [0, 1])

    # {
    #   "責務": {"test_rejects_duplicate_or_older": "同じ世代や古い世代の追加を拒否することを確かめる"},
    #   "処理": ["同じ世代番号の追加を拒否する", "古い世代番号の追加を拒否する"]
    # }
    def test_rejects_duplicate_or_older(self) -> None:
        history = retention.append_record((), rec(2, Fraction(1, 2)))
        with self.assertRaises(ValueError):
            retention.append_record(history, rec(2, Fraction(1, 2)))
        with self.assertRaises(ValueError):
            retention.append_record(history, rec(1, Fraction(1, 2)))


class BestReferenceTest(unittest.TestCase):
    # {
    #   "責務": {"test_window_limits_reference": "window の範囲内だけを比較の基準にすることを確かめる"},
    #   "処理": ["古い高い値を window の外に置く", "window が 1 のとき直前の値を選ぶ", "window が広いとき最良を選ぶ"]
    # }
    def test_window_limits_reference(self) -> None:
        history = (
            rec(0, Fraction(9, 10)),
            rec(1, Fraction(4, 10)),
            rec(2, Fraction(5, 10)),
            rec(3, Fraction(3, 10)),
        )
        self.assertEqual(retention.best_reference(history, 1).generation, 2)
        self.assertEqual(retention.best_reference(history, 3).generation, 0)

    # {
    #   "責務": {"test_tie_prefers_newer": "同点のときは新しい世代を選ぶことを確かめる"},
    #   "処理": ["同じ値の 2 世代を置く", "新しい方の世代番号を選ぶ"]
    # }
    def test_tie_prefers_newer(self) -> None:
        history = (rec(0, Fraction(1, 2)), rec(1, Fraction(1, 2)), rec(2, Fraction(1, 4)))
        self.assertEqual(retention.best_reference(history, 5).generation, 1)

    # {
    #   "責務": {"test_rejects_short_history_and_bad_window": "比較対象が無い場合と window が不正な場合を拒否することを確かめる"},
    #   "処理": ["記録 1 件を拒否する", "window 0 を拒否する"]
    # }
    def test_rejects_short_history_and_bad_window(self) -> None:
        with self.assertRaises(ValueError):
            retention.best_reference((rec(0, Fraction(1, 2)),), 1)
        history = (rec(0, Fraction(1, 2)), rec(1, Fraction(1, 2)))
        with self.assertRaises(ValueError):
            retention.best_reference(history, 0)


class DetectForgettingTest(unittest.TestCase):
    # {
    #   "責務": {"test_drop_over_tolerance_is_forgotten": "許容量を超える低下を忘却と判定することを確かめる"},
    #   "処理": ["0.60 から 0.45 への低下（0.15）を作る", "許容 0.10 で忘却になることを確かめる"]
    # }
    def test_drop_over_tolerance_is_forgotten(self) -> None:
        history = (rec(0, Fraction(3, 5)), rec(1, Fraction(9, 20)))
        report = retention.detect_forgetting(history, 1, Fraction(1, 10))
        self.assertEqual(report.drop, Fraction(3, 20))
        self.assertTrue(report.forgotten)
        self.assertEqual(report.reference.generation, 0)
        self.assertEqual(report.latest.generation, 1)

    # {
    #   "責務": {"test_boundary_and_improvement_not_forgotten": "低下量が許容量と同じ場合と改善した場合は忘却にしないことを確かめる"},
    #   "処理": ["低下量が tolerance と等しい場合を確かめる", "改善した場合に負の低下量になり忘却しないことを確かめる"]
    # }
    def test_boundary_and_improvement_not_forgotten(self) -> None:
        history = (rec(0, Fraction(1, 2)), rec(1, Fraction(2, 5)))
        report = retention.detect_forgetting(history, 1, Fraction(1, 10))
        self.assertEqual(report.drop, Fraction(1, 10))
        self.assertFalse(report.forgotten)
        improved = (rec(0, Fraction(1, 2)), rec(1, Fraction(3, 5)))
        report = retention.detect_forgetting(improved, 1, Fraction(0))
        self.assertTrue(report.drop < 0)
        self.assertFalse(report.forgotten)

    # {
    #   "責務": {"test_rejects_negative_tolerance": "負の許容量を拒否することを確かめる"},
    #   "処理": ["tolerance −1/10 で例外になることを確かめる"]
    # }
    def test_rejects_negative_tolerance(self) -> None:
        history = (rec(0, Fraction(1, 2)), rec(1, Fraction(1, 2)))
        with self.assertRaises(ValueError):
            retention.detect_forgetting(history, 1, Fraction(-1, 10))


class ReplayShareTest(unittest.TestCase):
    # {
    #   "責務": {"test_zero_below_tolerance_and_linear_ramp": "許容内は 0、超過分は saturation_drop まで比例し上限で止まることを確かめる"},
    #   "処理": ["許容内と許容ちょうどで 0 になることを確かめる", "中間値が比例することを確かめる", "飽和量以上で max_share になることを確かめる"]
    # }
    def test_zero_below_tolerance_and_linear_ramp(self) -> None:
        tol, sat, cap = Fraction(1, 20), Fraction(1, 5), Fraction(1, 2)
        self.assertEqual(retention.replay_share(Fraction(1, 25), tol, sat, cap), 0)
        self.assertEqual(retention.replay_share(tol, tol, sat, cap), 0)
        # 超過分は 3/40 で、許容量から飽和量までの幅 3/20 の半分なので、割合は上限の半分になる。
        self.assertEqual(retention.replay_share(Fraction(1, 8), tol, sat, cap), Fraction(1, 4))
        self.assertEqual(retention.replay_share(Fraction(1, 2), tol, sat, cap), cap)

    # {
    #   "責務": {"test_rejects_invalid_relations": "引数の関係が不正な場合を拒否することを確かめる"},
    #   "処理": ["飽和量が許容量以下を拒否する", "max_share が 1 以上を拒否する", "型が不正なら TypeError になることを確かめる"]
    # }
    def test_rejects_invalid_relations(self) -> None:
        with self.assertRaises(ValueError):
            retention.replay_share(Fraction(1, 2), Fraction(1, 10), Fraction(1, 10), Fraction(1, 2))
        with self.assertRaises(ValueError):
            retention.replay_share(Fraction(1, 2), Fraction(0), Fraction(1, 5), Fraction(1))
        with self.assertRaises(TypeError):
            retention.replay_share(0.5, Fraction(0), Fraction(1, 5), Fraction(1, 2))


class ReplayRowCountTest(unittest.TestCase):
    # {
    #   "責務": {"test_row_count_matches_share": "割合に応じた追加行数になることを確かめる"},
    #   "処理": ["割合 0 なら 0 行", "割合 1/2 なら新しい行数と同じ行数", "割合 1/3 なら半分になる", "切り捨てを確かめる"]
    # }
    def test_row_count_matches_share(self) -> None:
        self.assertEqual(retention.replay_row_count(100, Fraction(0)), 0)
        self.assertEqual(retention.replay_row_count(100, Fraction(1, 2)), 100)
        self.assertEqual(retention.replay_row_count(100, Fraction(1, 3)), 50)
        self.assertEqual(retention.replay_row_count(10, Fraction(1, 4)), 3)

    # {
    #   "責務": {"test_rejects_invalid_share": "1 以上の割合と負の行数を拒否することを確かめる"},
    #   "処理": ["share 1 を拒否する", "負の行数を拒否する"]
    # }
    def test_rejects_invalid_share(self) -> None:
        with self.assertRaises(ValueError):
            retention.replay_row_count(10, Fraction(1))
        with self.assertRaises(ValueError):
            retention.replay_row_count(-1, Fraction(1, 2))


class PlanReplayTest(unittest.TestCase):
    # {
    #   "責務": {"test_plan_connects_parts": "判定・割合・行数が一連の計算として一致することを確かめる"},
    #   "処理": ["0.60 → 0.40 の低下（0.20）を作る", "許容 0.05、飽和 0.15、上限 1/2 で割合 1/2 になることを確かめる", "新しい行数 100 に対して 100 行になることを確かめる", "忘却なしの場合は 0 行になることを確かめる"]
    # }
    def test_plan_connects_parts(self) -> None:
        history = (rec(0, Fraction(3, 5)), rec(1, Fraction(2, 5)))
        plan = retention.plan_replay(history, 1, Fraction(1, 20), Fraction(3, 20), Fraction(1, 2), 100)
        self.assertTrue(plan.report.forgotten)
        self.assertEqual(plan.share, Fraction(1, 2))
        self.assertEqual(plan.replay_rows, 100)
        stable = (rec(0, Fraction(3, 5)), rec(1, Fraction(3, 5)))
        plan = retention.plan_replay(stable, 1, Fraction(1, 20), Fraction(3, 20), Fraction(1, 2), 100)
        self.assertFalse(plan.report.forgotten)
        self.assertEqual(plan.replay_rows, 0)


if __name__ == "__main__":
    unittest.main()
