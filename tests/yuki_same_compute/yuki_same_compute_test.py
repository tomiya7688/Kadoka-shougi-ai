"""固定ノード比較の予算、対局対、判定と出力を検査する。"""

from __future__ import annotations

import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "yuki_same_compute"))
import yuki_same_compute as comparison  # noqa: E402


# {
#   "責務": {"ComparisonTest": "固定ノード比較の境界を合成記録で検証する"},
#   "引数": {}, "戻り値": {}
# }
class ComparisonTest(unittest.TestCase):
    def setUp(self):
        self.cfg = {
            "engines": {
                "a": {
                    "name": "candidate",
                    "command": "candidate",
                    "options": {"Threads": 1, "USI_Hash": 64},
                },
                "b": {
                    "name": "baseline",
                    "command": "baseline",
                    "options": {"Threads": 1, "USI_Hash": 64},
                },
            },
            "match": {
                "games": 4,
                "go": {"nodes": 1000},
                "pass_threshold": 0.55,
                "jobs": 1,
            },
        }
        self.games = [
            {
                "game": i,
                "opening": i // 2,
                "a_is_black": i % 2 == 0,
                "opening_moves": ["7g7f"],
                "result": "a_win",
                "reason": "resign",
            }
            for i in range(4)
        ]

    # {
    #   "責務": {"test_budget": "時間制・不一致・不正予算を拒否する"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_budget(self):
        comparison.validate_budget(self.cfg)
        for go in (
            {"byoyomi_ms": 100},
            {"nodes": 0},
            {"nodes": True},
            {"nodes": 10, "time_control": "main_time_only"},
        ):
            cfg = copy.deepcopy(self.cfg)
            cfg["match"]["go"] = go
            with self.assertRaises(ValueError):
                comparison.validate_budget(cfg)
        for count in (0, 3, True):
            cfg = copy.deepcopy(self.cfg)
            cfg["match"]["games"] = count
            with self.assertRaises(ValueError):
                comparison.validate_budget(cfg)
        self.cfg["engines"]["b"]["options"]["Threads"] = 2
        with self.assertRaises(ValueError):
            comparison.validate_budget(self.cfg)

    # {
    #   "責務": {"test_pair_validation": "欠落・重複・先後交換違反・異常終局を拒否する"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_pair_validation(self):
        for change in ("missing", "duplicate", "opening", "color", "crash"):
            games = copy.deepcopy(self.games)
            if change == "missing":
                games.pop()
            elif change == "duplicate":
                games[1]["game"] = 0
            elif change == "opening":
                games[1]["opening_moves"] = ["2g2f"]
            elif change == "color":
                games[1]["a_is_black"] = True
            else:
                games[1]["reason"] = "crash"
            with self.subTest(change=change), self.assertRaises(ValueError):
                comparison.evaluate_games(games, self.cfg)

    # {
    #   "責務": {"test_none_is_a_loss": "bestmove none の勝敗記録を受理し、引き分け記録を拒否する"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_none_is_a_loss(self):
        games = copy.deepcopy(self.games)
        games[0]["reason"] = "none"
        comparison.evaluate_games(games, self.cfg)
        games[0]["result"] = "draw"
        with self.assertRaises(ValueError):
            comparison.evaluate_games(games, self.cfg)

    # {
    #   "責務": {"test_decision": "局数不足の高得点を合格にせず、十分な得点で合格する"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_decision(self):
        report = comparison.evaluate_games(self.games, self.cfg)
        self.assertEqual(
            report["summary"]["verdict"], comparison.usi_match.VERDICT_HOLD
        )
        self.cfg["match"]["games"] = 100
        games = [dict(self.games[i % 4], game=i, opening=i // 2) for i in range(100)]
        report = comparison.evaluate_games(games, self.cfg)
        self.assertEqual(
            report["summary"]["verdict"], comparison.usi_match.VERDICT_PASS
        )
        self.assertEqual(report["budget"]["nodes_per_move"], 1000)

    # {
    #   "責務": {"test_fake_usi_integration": "偽エンジンへ同じ nodes が送られ、先後交換した結果が保存される"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_fake_usi_integration(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            cfg = copy.deepcopy(self.cfg)
            cfg["match"].update(
                games=2, opening_plies=0, max_plies=4, timeout_margin_ms=1000
            )
            fake = ROOT / "tests" / "usi_match" / "fake_usi_engine.py"
            for side in ("a", "b"):
                log = root / (side + ".log")
                cfg["engines"][side].update(
                    command=sys.executable,
                    args=[str(fake), "--mode", "resign", "--log-go", str(log)],
                )
            config = root / "input.json"
            config.write_text(json.dumps(cfg), encoding="utf-8")
            report = comparison.run_comparison(config, root / "results")
            self.assertEqual(report["summary"]["games"], 2)
            self.assertEqual(report["summary"]["a_win"], 1)
            self.assertEqual(report["summary"]["b_win"], 1)
            for side in ("a", "b"):
                self.assertEqual(
                    (root / (side + ".log")).read_text(encoding="utf-8").splitlines(),
                    ["go nodes 1000"],
                )

    # {
    #   "責務": {"test_run_writes_evidence": "対局実行の設定と判定を新規出力先に保存する"},
    #   "引数": {}, "戻り値": {}
    # }
    def test_run_writes_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            config = root / "input.json"
            config.write_text(json.dumps(self.cfg), encoding="utf-8")
            out = root / "results"

            def fake_match(cfg, directory, jobs):
                (Path(directory) / "games.jsonl").write_text(
                    "".join(json.dumps(game) + "\n" for game in self.games),
                    encoding="utf-8",
                )

            with patch.object(
                comparison.usi_match, "run_match", side_effect=fake_match
            ):
                report = comparison.run_comparison(config, out)
            self.assertEqual(
                json.loads((out / "comparison.json").read_text(encoding="utf-8")),
                report,
            )
            self.assertTrue((out / "config.json").is_file())
            with self.assertRaises(FileExistsError):
                comparison.run_comparison(config, out)


if __name__ == "__main__":
    unittest.main()
