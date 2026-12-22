"""fast_strong_tier.py（#549）の参加者設定の検査、quota、予算照合、Pareto frontier を検査する unittest。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/data_generation_tier を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "data_generation_tier"))

import fast_strong_tier  # noqa: E402

CANDIDATES_PATH = REPO_ROOT / "tools" / "data_generation_tier" / "candidates_v0.json"


# {
#   "責務": {"ready_entry": "対局に組める参加者設定の見本を作る"},
#   "処理": ["必須項目を埋めた dict を返す"],
#   "引数": {"pid": "participant_id", "tier": "所属", "method": "手法", "model_version": "学習済みの版（手法により必要）"},
#   "戻り値": {"entry": "status が ready の参加者設定"},
#   "エラー": {}
# }
def ready_entry(pid: str, tier: str = "strong", method: str = "incremental_handcrafted_pvs", model_version=None) -> dict:
    return {
        "participant_id": pid,
        "tier": tier,
        "method": method,
        "status": "ready",
        "cpu_ms_per_move": 1,
        "node_budget": 2000,
        "memory_limit_mb": 128,
        "uses_external_engine": False,
        "engine_version": "test-engine-v0",
        "model_version": model_version,
    }


class CandidateCatalogTest(unittest.TestCase):
    """同梱の候補設定（candidates_v0.json）が規則を満たすことを検査する。"""

    def setUp(self) -> None:
        self.entries = json.loads(CANDIDATES_PATH.read_text(encoding="utf-8"))

    def test_candidates_pass_validation(self) -> None:
        self.assertEqual(fast_strong_tier.validate_catalog(self.entries), [])

    def test_every_method_and_budget_is_listed_once(self) -> None:
        pairs = {(entry["method"], entry["cpu_ms_per_move"]) for entry in self.entries}
        expected = {(method, ms) for method in fast_strong_tier.METHODS for ms in fast_strong_tier.TIME_BUDGETS_MS}
        self.assertEqual(pairs, expected)
        self.assertEqual(len(self.entries), len(expected))

    def test_candidates_are_planned_without_versions(self) -> None:
        # 版はまだ無いので、候補は planned のままにし、版の値を作らない。
        for entry in self.entries:
            self.assertEqual(entry["status"], "planned")
            self.assertIsNone(entry["engine_version"])
            self.assertIsNone(entry["model_version"])
            self.assertFalse(entry["uses_external_engine"])

    def test_planned_candidates_are_not_scheduled(self) -> None:
        plan = fast_strong_tier.build_quota_plan(self.entries, 4)
        self.assertEqual(plan["pairs"], [])
        self.assertEqual(sum(plan["group_totals"].values()), 0)


class ValidationTest(unittest.TestCase):
    """validate_catalog が不正な設定を拒否することを検査する。"""

    def test_valid_ready_entry_passes(self) -> None:
        self.assertEqual(fast_strong_tier.validate_catalog([ready_entry("a")]), [])

    def test_rejects_non_list(self) -> None:
        self.assertTrue(fast_strong_tier.validate_catalog({"participant_id": "a"}))

    def test_rejects_missing_key(self) -> None:
        entry = ready_entry("a")
        del entry["node_budget"]
        errors = fast_strong_tier.validate_catalog([entry])
        self.assertTrue(any("node_budget" in message for message in errors))

    def test_rejects_unknown_method(self) -> None:
        entry = ready_entry("a", method="unknown")
        self.assertTrue(fast_strong_tier.validate_catalog([entry]))

    def test_rejects_budget_not_in_time_candidates(self) -> None:
        entry = ready_entry("a")
        entry["cpu_ms_per_move"] = 3
        self.assertTrue(fast_strong_tier.validate_catalog([entry]))

    def test_rejects_bool_as_budget(self) -> None:
        entry = ready_entry("a")
        entry["cpu_ms_per_move"] = True
        self.assertTrue(fast_strong_tier.validate_catalog([entry]))

    def test_rejects_non_positive_node_budget_and_memory(self) -> None:
        entry = ready_entry("a")
        entry["node_budget"] = 0
        entry["memory_limit_mb"] = -1
        self.assertEqual(len(fast_strong_tier.validate_catalog([entry])), 2)

    def test_rejects_external_engine_delegation(self) -> None:
        # 重い外部エンジンへの委譲は標準にしない（#549）。
        entry = ready_entry("a")
        entry["uses_external_engine"] = True
        errors = fast_strong_tier.validate_catalog([entry])
        self.assertTrue(any("uses_external_engine" in message for message in errors))

    def test_rejects_ready_without_engine_version(self) -> None:
        entry = ready_entry("a")
        entry["engine_version"] = None
        self.assertTrue(fast_strong_tier.validate_catalog([entry]))

    def test_rejects_ready_model_method_without_model_version(self) -> None:
        entry = ready_entry("a", method="light_nnue_search", model_version=None)
        self.assertTrue(fast_strong_tier.validate_catalog([entry]))

    def test_accepts_ready_model_method_with_model_version(self) -> None:
        entry = ready_entry("a", method="light_nnue_search", model_version="nnue-v0")
        self.assertEqual(fast_strong_tier.validate_catalog([entry]), [])

    def test_rejects_duplicate_participant_id(self) -> None:
        errors = fast_strong_tier.validate_catalog([ready_entry("a"), ready_entry("a")])
        self.assertTrue(any("重複" in message for message in errors))

    def test_rejects_non_object_entry(self) -> None:
        self.assertTrue(fast_strong_tier.validate_catalog(["not an object"]))


class QuotaPlanTest(unittest.TestCase):
    """build_quota_plan が所属の組ごとに別 quota を作ることを検査する。"""

    def setUp(self) -> None:
        self.entries = [
            ready_entry("s1", tier="strong"),
            ready_entry("s2", tier="strong"),
            ready_entry("e1", tier="existing"),
            ready_entry("w1", tier="weak"),
            ready_entry("w2", tier="weak"),
        ]

    def test_pairs_only_allowed_groups(self) -> None:
        plan = fast_strong_tier.build_quota_plan(self.entries, 4)
        pairs = {(item["a"], item["b"]): item["group"] for item in plan["pairs"]}
        self.assertEqual(pairs[("s1", "s2")], "strong_vs_strong")
        self.assertEqual(pairs[("e1", "s1")], "strong_vs_existing")
        self.assertEqual(pairs[("e1", "s2")], "strong_vs_existing")
        self.assertEqual(pairs[("w1", "w2")], "weak_vs_weak")
        # 強豪と弱い個体、既存同士、弱い個体と既存の組は対局に組まない。
        self.assertEqual(len(pairs), 4)

    def test_totals_are_counted_per_group(self) -> None:
        plan = fast_strong_tier.build_quota_plan(self.entries, 4)
        self.assertEqual(
            plan["group_totals"],
            {"strong_vs_strong": 4, "strong_vs_existing": 8, "weak_vs_weak": 4},
        )

    def test_first_mover_sides_are_balanced(self) -> None:
        plan = fast_strong_tier.build_quota_plan(self.entries, 6)
        for item in plan["pairs"]:
            self.assertEqual(item["a_first"], 3)
            self.assertEqual(item["b_first"], 3)
            self.assertEqual(item["a_first"] + item["b_first"], item["games"])

    def test_rejects_odd_games_per_pair(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.build_quota_plan(self.entries, 3)

    def test_rejects_zero_games_per_pair(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.build_quota_plan(self.entries, 0)

    def test_rejects_invalid_entries(self) -> None:
        broken = copy.deepcopy(self.entries)
        broken[0]["uses_external_engine"] = True
        with self.assertRaises(ValueError):
            fast_strong_tier.build_quota_plan(broken, 4)

    def test_planned_entries_are_excluded(self) -> None:
        entries = copy.deepcopy(self.entries)
        entries.append(
            {
                "participant_id": "s3",
                "tier": "strong",
                "method": "incremental_handcrafted_pvs",
                "status": "planned",
                "cpu_ms_per_move": 5,
                "node_budget": 10000,
                "memory_limit_mb": 128,
                "uses_external_engine": False,
                "engine_version": None,
                "model_version": None,
            }
        )
        plan = fast_strong_tier.build_quota_plan(entries, 4)
        self.assertFalse(any("s3" in (item["a"], item["b"]) for item in plan["pairs"]))


class RunRecordTest(unittest.TestCase):
    """check_run_record が CPU・ノード・メモリの予算超過を見つけることを検査する。"""

    def setUp(self) -> None:
        self.entry = ready_entry("a")

    def test_within_budget_has_no_violation(self) -> None:
        self.assertEqual(fast_strong_tier.check_run_record(self.entry, 1, 2000, 128), [])

    def test_reports_each_overrun(self) -> None:
        violations = fast_strong_tier.check_run_record(self.entry, 1.5, 2001, 129)
        self.assertEqual(len(violations), 3)

    def test_rejects_negative_measurement(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.check_run_record(self.entry, -1, 0, 0)


class EfficiencyTest(unittest.TestCase):
    """measure_efficiency と count_unique_useful_positions の計算を検査する。"""

    def test_divides_counts_by_cpu_seconds(self) -> None:
        result = fast_strong_tier.measure_efficiency(10, 500, 5.0)
        self.assertEqual(result["kifu_per_cpu_second"], 2.0)
        self.assertEqual(result["useful_positions_per_cpu_second"], 100.0)

    def test_rejects_zero_or_non_finite_cpu_seconds(self) -> None:
        for value in (0, -1.0, float("inf"), float("nan")):
            with self.assertRaises(ValueError):
                fast_strong_tier.measure_efficiency(1, 1, value)

    def test_rejects_negative_count(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.measure_efficiency(-1, 1, 1.0)

    def test_counts_unique_positions(self) -> None:
        self.assertEqual(fast_strong_tier.count_unique_useful_positions(["a", "b", "a"]), 2)

    def test_rejects_empty_position_key(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.count_unique_useful_positions(["a", ""])


class ParetoFrontierTest(unittest.TestCase):
    """pareto_frontier が支配される候補だけを除くことを検査する。"""

    def test_removes_dominated_points(self) -> None:
        points = [
            {"id": "fast-weak", "speed": 10, "strength": 1},
            {"id": "slow-strong", "speed": 1, "strength": 10},
            {"id": "dominated", "speed": 1, "strength": 1},
            {"id": "balanced", "speed": 5, "strength": 5},
        ]
        frontier = fast_strong_tier.pareto_frontier(points, ("speed", "strength"))
        self.assertEqual([p["id"] for p in frontier], ["fast-weak", "slow-strong", "balanced"])

    def test_equal_points_are_both_kept(self) -> None:
        points = [{"id": "x", "speed": 1, "strength": 1}, {"id": "y", "speed": 1, "strength": 1}]
        self.assertEqual(len(fast_strong_tier.pareto_frontier(points, ("speed", "strength"))), 2)

    def test_rejects_missing_or_non_finite_value(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.pareto_frontier([{"speed": 1}], ("speed", "strength"))
        with self.assertRaises(ValueError):
            fast_strong_tier.pareto_frontier([{"speed": float("nan"), "strength": 1}], ("speed", "strength"))

    def test_rejects_empty_metric_list(self) -> None:
        with self.assertRaises(ValueError):
            fast_strong_tier.pareto_frontier([{"speed": 1}], ())


class CliTest(unittest.TestCase):
    """CLI の終了コードと出力を検査する。"""

    def run_cli(self, argv) -> tuple[int, str]:
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer), contextlib.redirect_stderr(io.StringIO()):
            code = fast_strong_tier.main(argv)
        return code, buffer.getvalue()

    def test_validate_candidates_succeeds(self) -> None:
        code, output = self.run_cli(["validate", str(CANDIDATES_PATH)])
        self.assertEqual(code, 0)
        self.assertIn("検査成功", output)

    def test_validate_rejects_invalid_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.json"
            path.write_text(json.dumps([ready_entry("a", method="unknown")]), encoding="utf-8")
            code, _ = self.run_cli(["validate", str(path)])
        self.assertEqual(code, 1)

    def test_unreadable_file_returns_two(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "broken.json"
            path.write_text("[", encoding="utf-8")
            code, _ = self.run_cli(["validate", str(path)])
        self.assertEqual(code, 2)

    def test_plan_prints_json(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ready.json"
            path.write_text(json.dumps([ready_entry("s1"), ready_entry("s2")]), encoding="utf-8")
            code, output = self.run_cli(["plan", str(path), "--games-per-pair", "2"])
        self.assertEqual(code, 0)
        plan = json.loads(output)
        self.assertEqual(plan["group_totals"]["strong_vs_strong"], 2)


if __name__ == "__main__":
    unittest.main()
