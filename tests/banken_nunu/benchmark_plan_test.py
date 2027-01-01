"""番犬ヌーヌーの benchmark の実行計画（#516）の検査（標準ライブラリの unittest のみ。実対局は行わない）。"""

from __future__ import annotations

import io
import contextlib
import json
import sys
import tempfile
import unittest
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))
sys.path.insert(0, str(REPO / "tools" / "usi_match"))

import benchmark as bm  # noqa: E402
import benchmark_plan as bp  # noqa: E402
import usi_match as um  # noqa: E402

BANKEN = {"name": "banken_nunu", "command": "/opt/banken/engine"}
BASELINES = {
    "normal_learning": {"name": "normal", "command": "/opt/normal/engine"},
    "opening_provider_only": {"name": "opening", "command": "/opt/opening/engine"},
}


class PlanBuildTest(unittest.TestCase):
    def test_each_baseline_gets_a_valid_pair_config(self) -> None:
        plan = bp.build_plan(BANKEN, BASELINES, games=4, seed=7, go={"nodes": 500})
        self.assertEqual(list(plan), list(bm.BASELINES))
        for name in bm.BASELINES:
            cfg = plan[name]
            self.assertEqual(cfg["engines"]["a"]["command"], BANKEN["command"])
            self.assertEqual(cfg["engines"]["b"]["command"], BASELINES[name]["command"])
            self.assertEqual(cfg["match"]["games"], 4)
            self.assertEqual(cfg["match"]["seed"], 7)
            self.assertEqual(cfg["match"]["go"], {"nodes": 500})
            # usi_match の検証をもう一度通ること（既定値も補われている）
            um.validate_config(json.loads(json.dumps(cfg)))

    def test_odd_game_count_is_rejected_by_usi_match_rules(self) -> None:
        with self.assertRaises(um.ConfigError):
            bp.build_pair_config(BANKEN, BASELINES["normal_learning"], games=3)

    def test_baseline_names_must_match_gate_set(self) -> None:
        with self.assertRaises(ValueError):
            bp.build_plan(BANKEN, {"normal_learning": BASELINES["normal_learning"]})
        with self.assertRaises(ValueError):
            bp.build_plan(BANKEN, {**BASELINES, "extra": BASELINES["normal_learning"]})

    def test_default_go_is_nodes_when_not_given(self) -> None:
        cfg = bp.build_pair_config(BANKEN, BASELINES["normal_learning"], games=2)
        self.assertEqual(cfg["match"]["go"], {"nodes": bp.DEFAULT_NODES})


class PlanWriteAndRunTest(unittest.TestCase):
    def test_write_plan_files_can_be_loaded_by_usi_match(self) -> None:
        plan = bp.build_plan(BANKEN, BASELINES, games=2)
        with tempfile.TemporaryDirectory() as tmp:
            paths = bp.write_plan(plan, Path(tmp) / "plan")
            self.assertEqual(set(paths), set(bm.BASELINES))
            for name, path in paths.items():
                loaded = um.load_config(str(path))
                self.assertEqual(loaded["engines"]["b"]["command"], BASELINES[name]["command"])

    def test_run_plan_runs_one_pair_at_a_time_in_order(self) -> None:
        plan = bp.build_plan(BANKEN, BASELINES, games=2)
        calls: list[list[str]] = []

        def fake_runner(cmd, check=False):
            calls.append(list(cmd))
            return subprocess.CompletedProcess(cmd, 0)

        with tempfile.TemporaryDirectory() as tmp:
            codes = bp.run_plan(plan, Path(tmp) / "run", runner=fake_runner)
        self.assertEqual(codes, {name: 0 for name in bm.BASELINES})
        self.assertEqual(len(calls), 2)
        for cmd, name in zip(calls, bm.BASELINES):
            self.assertEqual(cmd[1], "-I")
            self.assertTrue(cmd[2].endswith("usi_match.py"))
            self.assertIn(f"{name}.config.json", cmd[cmd.index("--config") + 1])
            self.assertTrue(cmd[cmd.index("--out") + 1].endswith(name))

    def test_run_plan_stops_at_first_failure(self) -> None:
        plan = bp.build_plan(BANKEN, BASELINES, games=2)
        calls: list[str] = []

        def failing_runner(cmd, check=False):
            calls.append(cmd[cmd.index("--config") + 1])
            return subprocess.CompletedProcess(cmd, 1)

        with tempfile.TemporaryDirectory() as tmp:
            codes = bp.run_plan(plan, Path(tmp) / "run", runner=failing_runner)
        self.assertEqual(codes, {"normal_learning": 1})
        self.assertEqual(len(calls), 1)


class CliTest(unittest.TestCase):
    def test_default_writes_configs_without_running(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out = io.StringIO()
            argv = [
                "--banken-command", BANKEN["command"],
                "--normal-learning-command", BASELINES["normal_learning"]["command"],
                "--opening-provider-only-command", BASELINES["opening_provider_only"]["command"],
                "--games", "2",
                "--out-dir", str(Path(tmp) / "plan"),
            ]
            with contextlib.redirect_stdout(out):
                code = bp.main(argv)
            self.assertEqual(code, 0)
            self.assertTrue((Path(tmp) / "plan" / "normal_learning.config.json").exists())
            self.assertFalse((Path(tmp) / "plan" / "normal_learning").exists())

    def test_bad_input_returns_two(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            err = io.StringIO()
            argv = [
                "--banken-command", BANKEN["command"],
                "--normal-learning-command", BASELINES["normal_learning"]["command"],
                "--opening-provider-only-command", BASELINES["opening_provider_only"]["command"],
                "--games", "3",
                "--out-dir", str(Path(tmp) / "plan"),
            ]
            with contextlib.redirect_stderr(err):
                code = bp.main(argv)
            self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
