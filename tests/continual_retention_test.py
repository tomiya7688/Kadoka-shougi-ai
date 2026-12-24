"""継続学習の保持評価 v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "continual_retention"))

import continual_retention as cr  # noqa: E402


# {
#   "責務": {"ContinualRetentionTest": "継続学習の保持評価 v1 の忘却量・合否・比較・混入率の規則を確かめる"},
#   "処理": ["手計算の対局記録で忘却量と合否を比べる", "比較表の並びを確かめる", "不正入力を確かめる"],
#   "補足": ["期待値は対局記録から手計算で書く"]
# }
class ContinualRetentionTest(unittest.TestCase):
    # {
    #   "責務": {"_history": "手計算用の 2 世代の記録を作る"},
    #   "処理": [
    #     "世代 1 は current・old_generation・rare_style を測る",
    #     "世代 2 は specialist を加え、old_generation を下げる"
    #   ],
    #   "戻り値": "世代記録の list",
    #   "補足": ["得点率: A 0.6→0.7、G0 0.5→0.3、R 0.4→0.4、S 0.5（新規）"]
    # }
    @staticmethod
    def _history() -> list[dict]:
        return [
            {
                "generation": 1,
                "measures": [
                    {"kind": "current", "name": "A", "wins": 6, "draws": 0, "losses": 4},
                    {"kind": "old_generation", "name": "G0", "wins": 5, "draws": 0, "losses": 5},
                    {"kind": "rare_style", "name": "R", "wins": 3, "draws": 2, "losses": 5},
                ],
            },
            {
                "generation": 2,
                "measures": [
                    {"kind": "current", "name": "A", "wins": 7, "draws": 0, "losses": 3},
                    {"kind": "old_generation", "name": "G0", "wins": 3, "draws": 0, "losses": 7},
                    {"kind": "rare_style", "name": "R", "wins": 4, "draws": 0, "losses": 6},
                    {"kind": "specialist", "name": "S", "wins": 5, "draws": 0, "losses": 5},
                ],
            },
        ]

    def test_forgetting_is_drop_from_best_earlier_score(self) -> None:
        report = cr.retention_report(self._history())
        self.assertEqual(report["generation"], 2)
        items = {(i["kind"], i["name"]): i for i in report["items"]}
        # old_generation G0 は 0.5 から 0.3 へ下がったので忘却量は 0.2
        self.assertAlmostEqual(items[("old_generation", "G0")]["forgetting"], 0.2)
        # current A は上がったので忘却量は 0
        self.assertAlmostEqual(items[("current", "A")]["forgetting"], 0.0)
        # 前に測られていない specialist は忘却量を数えない
        self.assertIsNone(items[("specialist", "S")]["forgetting"])
        self.assertAlmostEqual(report["max_forgetting"], 0.2)
        self.assertAlmostEqual(report["mean_forgetting_by_kind"]["old_generation"], 0.2)
        self.assertIsNone(report["mean_forgetting_by_kind"]["specialist"])
        self.assertAlmostEqual(report["current_score"], 0.7)

    def test_gate_reports_each_failure(self) -> None:
        report = cr.retention_report(self._history())
        ok, reasons = cr.passes_retention_gate(report, max_forgetting=0.1, min_current_score=0.5)
        self.assertFalse(ok)
        self.assertEqual(len(reasons), 1)
        self.assertIn("old_generation:G0", reasons[0])
        ok, reasons = cr.passes_retention_gate(report, max_forgetting=0.25, min_current_score=0.5)
        self.assertTrue(ok)
        self.assertEqual(reasons, [])
        ok, reasons = cr.passes_retention_gate(report, max_forgetting=0.25, min_current_score=0.8)
        self.assertFalse(ok)
        self.assertIn("current", reasons[0])

    def test_gate_fails_without_current_measure(self) -> None:
        history = [
            {
                "generation": 1,
                "measures": [
                    {"kind": "old_generation", "name": "G0", "wins": 1, "draws": 0, "losses": 1},
                ],
            }
        ]
        ok, reasons = cr.passes_retention_gate(cr.retention_report(history), 0.5, 0.5)
        self.assertFalse(ok)
        self.assertIn("current の測定がありません", reasons)

    def test_compare_candidates_orders_passed_then_forgetting(self) -> None:
        # distillation は忘却 0、replay は G0 だけ 0.2 下がる、bad は current が弱いので不合格
        distillation = self._history()
        distillation[1]["measures"][0]["wins"] = 6
        distillation[1]["measures"][0]["losses"] = 4
        distillation[1]["measures"][1]["wins"] = 5
        distillation[1]["measures"][1]["losses"] = 5
        bad = self._history()
        bad[1]["measures"][0]["wins"] = 3
        bad[1]["measures"][0]["losses"] = 7
        rows = cr.compare_candidates(
            {"replay": self._history(), "distillation": distillation, "bad": bad},
            max_forgetting=0.25,
            min_current_score=0.5,
        )
        self.assertEqual([row["candidate"] for row in rows], ["distillation", "replay", "bad"])
        self.assertTrue(rows[0]["passed"])
        self.assertAlmostEqual(rows[0]["mean_forgetting"], 0.0)
        self.assertAlmostEqual(rows[1]["mean_forgetting"], 0.2 / 3)
        self.assertFalse(rows[2]["passed"])

    def test_balanced_shares_are_equal_over_non_empty_buckets(self) -> None:
        shares = cr.balanced_replay_shares({"old": 10, "rare": 0, "hof": 5})
        self.assertEqual(shares, {"old": 0.5, "rare": 0.0, "hof": 0.5})
        shares = cr.balanced_replay_shares({"old": 10, "hof": 5}, total_share=0.4)
        self.assertAlmostEqual(shares["old"], 0.2)
        self.assertAlmostEqual(shares["hof"], 0.2)

    def test_replay_share_follows_forgetting_with_dead_band(self) -> None:
        # 忘却が上限を超えたら増やす
        self.assertAlmostEqual(cr.adjust_replay_share(0.2, 0.2, 0.1), 0.25)
        # 上限の半分未満なら減らす
        self.assertAlmostEqual(cr.adjust_replay_share(0.2, 0.01, 0.1), 0.15)
        # 間（上限の半分以上、上限以下）は据え置く
        self.assertAlmostEqual(cr.adjust_replay_share(0.2, 0.07, 0.1), 0.2)
        # 上限と下限で止める
        self.assertAlmostEqual(cr.adjust_replay_share(0.48, 0.2, 0.1, step=0.05, upper=0.5), 0.5)
        self.assertAlmostEqual(cr.adjust_replay_share(0.02, 0.0, 0.1, step=0.05, lower=0.0), 0.0)

    def test_invalid_inputs_are_rejected(self) -> None:
        with self.assertRaises(ValueError):
            cr.retention_report([])
        with self.assertRaises(ValueError):
            cr.retention_report([{"generation": 2, "measures": []}, {"generation": 2, "measures": []}])
        bad_wins = self._history()
        bad_wins[0]["measures"][0]["wins"] = True
        with self.assertRaises(ValueError):
            cr.retention_report(bad_wins)
        empty_games = self._history()
        empty_games[0]["measures"][0].update({"wins": 0, "draws": 0, "losses": 0})
        with self.assertRaises(ValueError):
            cr.retention_report(empty_games)
        duplicated = self._history()
        duplicated[1]["measures"].append(dict(duplicated[1]["measures"][0]))
        with self.assertRaises(ValueError):
            cr.retention_report(duplicated)
        with self.assertRaises(ValueError):
            cr.balanced_replay_shares({"old": 0, "rare": 0})
        with self.assertRaises(ValueError):
            cr.balanced_replay_shares({"old": 3}, total_share=0.0)
        with self.assertRaises(ValueError):
            cr.passes_retention_gate(cr.retention_report(self._history()), 1.5, 0.5)
        with self.assertRaises(ValueError):
            cr.adjust_replay_share(0.2, 0.1, 0.1, step=0.0)

    def test_distillation_kl_hand_computed(self) -> None:
        # 手計算: KL([0.5, 0.5] || [0.25, 0.75]) = 0.5*ln2 + 0.5*ln(2/3)
        expected = 0.5 * math.log(2.0) + 0.5 * math.log(2.0 / 3.0)
        self.assertAlmostEqual(cr.distillation_kl([0.5, 0.5], [0.25, 0.75]), expected, places=12)
        self.assertAlmostEqual(cr.distillation_kl([0.2, 0.8], [0.2, 0.8]), 0.0, places=12)
        # 教師の確率 0 の項は寄与 0
        self.assertAlmostEqual(cr.distillation_kl([0.0, 1.0], [0.3, 0.7]), math.log(1.0 / 0.7), places=12)
        # 生徒が 0 で教師が正なら無限大
        self.assertEqual(cr.distillation_kl([0.5, 0.5], [1.0, 0.0]), math.inf)

    def test_distillation_kl_rejects_invalid(self) -> None:
        with self.assertRaises(ValueError):
            cr.distillation_kl([0.5, 0.5], [1.0])
        with self.assertRaises(ValueError):
            cr.distillation_kl([0.6, 0.6], [0.5, 0.5])
        with self.assertRaises(ValueError):
            cr.distillation_kl([1.2, -0.2], [0.5, 0.5])
        with self.assertRaises(ValueError):
            cr.distillation_kl([], [])
        with self.assertRaises(ValueError):
            cr.distillation_kl([True, 0.0], [0.5, 0.5])

    def test_regularization_penalty_hand_computed(self) -> None:
        # 手計算: 2 * (1*(1-0)^2 + 0.5*(2-4)^2) = 2 * (1 + 2) = 6
        self.assertAlmostEqual(
            cr.regularization_penalty([1.0, 2.0], [0.0, 4.0], [1.0, 0.5], strength=2.0), 6.0
        )
        self.assertEqual(cr.regularization_penalty([3.0], [3.0], [1.0], strength=0.0), 0.0)

    def test_regularization_penalty_rejects_invalid(self) -> None:
        with self.assertRaises(ValueError):
            cr.regularization_penalty([1.0], [1.0, 2.0], [1.0], strength=1.0)
        with self.assertRaises(ValueError):
            cr.regularization_penalty([1.0], [1.0], [-1.0], strength=1.0)
        with self.assertRaises(ValueError):
            cr.regularization_penalty([1.0], [1.0], [1.0], strength=-0.1)
        with self.assertRaises(ValueError):
            cr.regularization_penalty([float("nan")], [1.0], [1.0], strength=1.0)
        with self.assertRaises(ValueError):
            cr.regularization_penalty([], [], [], strength=1.0)

    def test_temperature_kl_hand_values(self) -> None:
        # 手計算: logits [1,0] と [0,1] の softmax は (e/(e+1), 1/(e+1)) と逆順。
        # KL = (a - b) × ln(a/b) で、ln(a/b) = 1、a - b = tanh(0.5) になる。
        expected = math.tanh(0.5)
        self.assertAlmostEqual(cr.distillation_kl_with_temperature([1.0, 0.0], [0.0, 1.0]), expected, places=9)
        # 温度 2 で logits を 2 倍にすると、T=1 の値の T^2 = 4 倍になる。
        self.assertAlmostEqual(
            cr.distillation_kl_with_temperature([2.0, 0.0], [0.0, 2.0], temperature=2.0),
            4.0 * expected,
            places=9,
        )
        self.assertAlmostEqual(cr.distillation_kl_with_temperature([0.3, 0.7], [0.3, 0.7]), 0.0, places=12)
        self.assertEqual(cr.DEFAULT_DISTILL_TEMPERATURE, 1.0)

    def test_temperature_kl_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            cr.distillation_kl_with_temperature([1.0, 0.0], [0.0, 1.0], temperature=0.0)
        with self.assertRaises(ValueError):
            cr.distillation_kl_with_temperature([1.0, 0.0], [0.0, 1.0], temperature=-1.0)
        with self.assertRaises(ValueError):
            cr.distillation_kl_with_temperature([1.0, 0.0], [0.0])
        with self.assertRaises(ValueError):
            cr.distillation_kl_with_temperature([], [])
        with self.assertRaises(ValueError):
            cr.distillation_kl_with_temperature([float("inf"), 0.0], [0.0, 1.0])

    def test_normalize_importance_mean_is_one(self) -> None:
        self.assertEqual(cr.normalize_importance([1.0, 3.0]), [0.5, 1.5])
        self.assertEqual(cr.normalize_importance([2.0, 2.0, 2.0]), [1.0, 1.0, 1.0])
        self.assertEqual(cr.normalize_importance([0.0, 4.0]), [0.0, 2.0])
        with self.assertRaises(ValueError):
            cr.normalize_importance([0.0, 0.0])
        with self.assertRaises(ValueError):
            cr.normalize_importance([-1.0, 2.0])
        with self.assertRaises(ValueError):
            cr.normalize_importance([])

    def test_adapter_size_hand_values(self) -> None:
        # 手計算: 64 × 32 の全体は 2048 要素。rank 8 のアダプタは 8 × 96 = 768 要素で、比は 0.375。
        size = cr.adapter_size(64, 32, rank=8)
        self.assertEqual(size["full"], 2048)
        self.assertEqual(size["adapter"], 768)
        self.assertAlmostEqual(size["ratio"], 0.375, places=12)
        self.assertEqual(cr.adapter_size(64, 32)["adapter"], cr.DEFAULT_ADAPTER_RANK * 96)

    def test_adapter_size_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            cr.adapter_size(64, 32, rank=33)
        with self.assertRaises(ValueError):
            cr.adapter_size(64, 32, rank=0)
        with self.assertRaises(ValueError):
            cr.adapter_size(0, 32)
        with self.assertRaises(ValueError):
            cr.adapter_size(64.0, 32)
        with self.assertRaises(ValueError):
            cr.adapter_size(True, 32)

    def test_candidate_status_names_dependencies(self) -> None:
        for name, status in cr.CANDIDATE_STATUS.items():
            if status.startswith("未実装"):
                self.assertIn("依存:", status, name)


if __name__ == "__main__":
    unittest.main()
