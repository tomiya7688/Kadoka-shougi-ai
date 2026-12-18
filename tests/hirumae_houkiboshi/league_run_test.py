"""league_run.py（League 登録と対局測定）と manifest の participant 検査を調べる unittest。"""

from __future__ import annotations

import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

import league_run  # noqa: E402
from manifest import ManifestError, load_manifest, validate_league_participant  # noqa: E402


# {
#   "責務": {"RegistrationTests": "登録の記録の再現性と形式を検査する"},
#   "副作用": "なし"
# }
class RegistrationTests(unittest.TestCase):
    def test_config_hash_is_stable_and_order_free(self) -> None:
        self.assertEqual(league_run.config_hash({"a": 1, "b": 2}), league_run.config_hash({"b": 2, "a": 1}))
        self.assertNotEqual(league_run.config_hash({"a": 1}), league_run.config_hash({"a": 2}))

    def test_manifest_participant_matches_current_settings(self) -> None:
        manifest = load_manifest()
        expected = league_run.participant_record(
            manifest["model_version"], league_run.DEFAULT_MARGIN_CP, league_run.DEFAULT_DEPTH, league_run.DEFAULT_NODES
        )
        self.assertEqual(manifest["league"]["participant"], expected)

    def test_participant_validation_rejects_bad_records(self) -> None:
        good = copy.deepcopy(load_manifest()["league"]["participant"])
        self.assertTrue(validate_league_participant(good))
        for key, value in (("kind", "unknown"), ("layer", "x"), ("family", "bad family"), ("search_config_hash", "sha256:xyz")):
            broken = dict(good)
            broken[key] = value
            with self.assertRaises(ManifestError):
                validate_league_participant(broken)


# {
#   "責務": {"PlanTests": "対局計画が同一計算量・並列 1 の条件になっているかを検査する"},
#   "副作用": "なし"
# }
class PlanTests(unittest.TestCase):
    def test_same_compute_between_arms(self) -> None:
        matches = league_run.plan_matches("all", "E", 10, 4, Path("/w"))
        names = [name for name, _, _ in matches]
        self.assertIn("ab_anchored_vs_scalar", names)
        self.assertIn("ab_leaf_vs_scalar", names)
        self.assertEqual(sum(n.startswith("pool_hirumae_vs_") for n in names), sum(n.startswith("pool_scalar_vs_") for n in names))
        for _, config, _ in matches:
            self.assertEqual(config["match"]["jobs"], 1)
            self.assertEqual(config["match"]["go"]["nodes"], league_run.DEFAULT_NODES)
        by_name = {name: config for name, config, _ in matches}
        ab = by_name["ab_anchored_vs_scalar"]["engines"]
        self.assertEqual(ab["a"]["options"]["Depth"], ab["b"]["options"]["Depth"])
        self.assertEqual(ab["a"]["options"]["EvalTerms"], ab["b"]["options"]["EvalTerms"])
        # 同じ相手との対局では、真昼のほうき星と scalar 基準で相手の設定が同じ。
        hirumae = by_name["pool_hirumae_vs_kadoka_d4_mat_pst"]["engines"]["b"]
        scalar = by_name["pool_scalar_vs_kadoka_d4_mat_pst"]["engines"]["b"]
        self.assertEqual(hirumae, scalar)

    def test_heldout_opponents_use_unseen_evaluations(self) -> None:
        trained = {"material=1", "material=1,king_safety=1", "material=1,mobility=2", "material=1,king_safety=1,piece_square=1"}
        for name, spec in league_run.POOL_OPPONENTS.items():
            if spec["role"] == "heldout":
                self.assertNotIn(spec["eval"], trained, name)

    def test_elo_from_score(self) -> None:
        self.assertEqual(league_run.elo_from_score(0.5), 0.0)
        self.assertGreater(league_run.elo_from_score(0.7), 0.0)
        self.assertEqual(league_run.elo_from_score(1.0), league_run.elo_from_score(0.99))


# {
#   "責務": {"SummaryTests": "対局出力の集計（勝率・区間・遅延・逸脱率）を検査する"},
#   "副作用": "一時ディレクトリへ書く"
# }
class SummaryTests(unittest.TestCase):
    def test_summarize_match(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            games = [
                {"game": 0, "a_is_black": True, "result": "a_win", "move_times": [
                    {"color": "black", "elapsed_ms": 100}, {"color": "white", "elapsed_ms": 10}]},
                {"game": 1, "a_is_black": False, "result": "draw", "move_times": [
                    {"color": "black", "elapsed_ms": 20}, {"color": "white", "elapsed_ms": 200}]},
            ]
            (out / "games.jsonl").write_text("\n".join(json.dumps(g) for g in games), encoding="utf-8")
            trace = out / "trace.jsonl"
            trace.write_text(
                json.dumps({"deviated": True, "policy": "ev", "considered": 3, "child_nodes": 100}) + "\n"
                + json.dumps({"deviated": False, "policy": "safe", "considered": 1, "child_nodes": 300}) + "\n",
                encoding="utf-8",
            )
            summary = league_run.summarize_match(out, str(trace))
        self.assertEqual((summary["a_win"], summary["b_win"], summary["draw"]), (1, 0, 1))
        self.assertEqual(summary["score"], 0.75)
        self.assertEqual(summary["latency_ms"]["a"]["mean_ms"], 150.0)
        self.assertEqual(summary["latency_ms"]["b"]["mean_ms"], 15.0)
        self.assertEqual(summary["policy_trace"]["deviation_rate"], 0.5)
        self.assertEqual(summary["policy_trace"]["mean_child_nodes"], 200.0)


if __name__ == "__main__":
    unittest.main()
