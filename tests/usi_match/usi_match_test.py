"""usi_match の単体・結合テスト（偽エンジンだけで完結する）。"""

import copy
import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "usi_match"))
import usi_match  # noqa: E402

FAKE = os.path.join(HERE, "fake_usi_engine.py")


# {
#   "責務": {"engine": "偽エンジンの設定を作る"},
#   "処理": ["mode と at_ply を引数にした設定辞書を返す"],
#   "引数": {"name": "表示名", "mode": "偽エンジンのモード", "at_ply": "モードが効く手数"},
#   "戻り値": {"spec": "engines.a/b 用の辞書"}
# }
def engine(name, mode="play", at_ply=0):
    return {"name": name, "command": sys.executable, "args": [FAKE, "--mode", mode, "--at-ply", str(at_ply)], "options": {}}


# {
#   "責務": {"make_cfg": "テスト用の設定を作る"},
#   "処理": ["既定の match 設定に上書きを反映する"],
#   "引数": {"a": "a の設定", "b": "b の設定", "match": "match への上書き"},
#   "戻り値": {"cfg": "設定辞書"}
# }
def make_cfg(a, b, **match):
    m = {"games": 2, "seed": 1, "go": {"nodes": 10}, "max_plies": 12, "opening_plies": 2,
         "jobs": 1, "timeout_margin_ms": 500, "pass_threshold": 0.55}
    m.update(match)
    return {"engines": {"a": a, "b": b}, "match": m}


# {
#   "責務": {"MatchTest": "対局規則・終局判定・集計・設定検証を検査する"},
#   "フィールド": {},
#   "処理": ["偽エンジンで対局する", "計算値を検算する"]
# }
class MatchTest(unittest.TestCase):
    # 設定を検証して対局を実行し、(要約, 各局の結果) を返す
    def run_cfg(self, cfg, jobs=1):
        cfg = usi_match.validate_config(cfg)
        with tempfile.TemporaryDirectory() as d:
            summary = usi_match.run_match(cfg, d, jobs)
            with open(os.path.join(d, "games.jsonl"), encoding="utf-8") as f:
                games = sorted((json.loads(x) for x in f), key=lambda g: g["game"])
            self.assertTrue(os.path.exists(os.path.join(d, "summary.json")))
        return summary, games

    def test_color_swap_and_same_opening(self):
        s, g = self.run_cfg(make_cfg(engine("a"), engine("b"), games=4), jobs=2)
        self.assertEqual(len(g), 4)
        self.assertEqual([x["a_is_black"] for x in g], [True, False, True, False])
        self.assertEqual(g[0]["opening_moves"], g[1]["opening_moves"])
        self.assertEqual(g[2]["opening_moves"], g[3]["opening_moves"])
        self.assertEqual(len(g[0]["opening_moves"]), 2)
        self.assertEqual(s["draw"], 4)

    def test_opening_reproducible(self):
        _, g1 = self.run_cfg(make_cfg(engine("a"), engine("b"), games=4, seed=7))
        _, g2 = self.run_cfg(make_cfg(engine("a"), engine("b"), games=4, seed=7))
        self.assertEqual([x["opening_moves"] for x in g1], [x["opening_moves"] for x in g2])

    def test_max_plies_draw(self):
        _, g = self.run_cfg(make_cfg(engine("a"), engine("b")))
        for x in g:
            self.assertEqual((x["result"], x["reason"], x["plies"]), ("draw", "max_plies", 12))

    def test_resign(self):
        # a が at_ply 手目以降 resign する: a の負け
        s, g = self.run_cfg(make_cfg(engine("a", "resign", 2), engine("b")))
        self.assertTrue(all(x["result"] == "b_win" and x["reason"] == "resign" for x in g))
        self.assertEqual(s["b_win"], 2)

    def test_win_declaration(self):
        s, g = self.run_cfg(make_cfg(engine("a"), engine("b", "win", 2)))
        self.assertTrue(all(x["result"] == "b_win" and x["reason"] == "win" for x in g))

    def test_none(self):
        _, g = self.run_cfg(make_cfg(engine("a", "none", 2), engine("b")))
        self.assertTrue(all(x["result"] == "b_win" and x["reason"] == "none" for x in g))

    def test_timeout(self):
        _, g = self.run_cfg(make_cfg(engine("a"), engine("b", "timeout", 2), timeout_margin_ms=300))
        self.assertTrue(all(x["result"] == "a_win" and x["reason"] == "timeout" for x in g))

    def test_crash(self):
        _, g = self.run_cfg(make_cfg(engine("a", "crash", 2), engine("b")))
        self.assertTrue(all(x["result"] == "b_win" and x["reason"] == "crash" for x in g))

    def test_startup_failure(self):
        bad = {"name": "bad", "command": os.path.join(HERE, "no_such_engine"), "options": {}}
        cfg = usi_match.validate_config(make_cfg(bad, engine("b")))
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(usi_match.EngineStartError):
                usi_match.run_match(cfg, d, 1)

    def test_wilson_known_values(self):
        lo, hi = usi_match.wilson_interval(50, 100)
        self.assertAlmostEqual(lo, 0.4038, places=3)
        self.assertAlmostEqual(hi, 0.5962, places=3)
        lo, hi = usi_match.wilson_interval(80, 100)
        self.assertAlmostEqual(lo, 0.7112, places=3)
        self.assertAlmostEqual(hi, 0.8666, places=3)
        self.assertEqual(usi_match.wilson_interval(0, 0), (0.0, 1.0))
        lo, hi = usi_match.wilson_interval(10, 10)
        self.assertAlmostEqual(hi, 1.0, places=9)

    def test_judge_boundaries(self):
        self.assertEqual(usi_match.judge(0.55, 0.7, 0.55), "合格")
        self.assertEqual(usi_match.judge(0.549, 0.7, 0.55), "判定保留")
        self.assertEqual(usi_match.judge(0.3, 0.55, 0.55), "判定保留")
        self.assertEqual(usi_match.judge(0.3, 0.549, 0.55), "不合格")

    def test_summarize(self):
        games = [{"result": "a_win", "reason": "resign"}] * 3 + [
            {"result": "b_win", "reason": "timeout"},
            {"result": "draw", "reason": "max_plies"},
            {"result": "draw", "reason": "max_plies"},
        ]
        s = usi_match.summarize(games, 0.5)
        self.assertEqual((s["a_win"], s["b_win"], s["draw"]), (3, 1, 2))
        self.assertAlmostEqual(s["score"], 4.0 / 6.0)
        self.assertEqual(s["reasons"], {"resign": 3, "timeout": 1, "max_plies": 2})
        lo, hi = usi_match.wilson_interval(4.0, 6)
        self.assertEqual((s["wilson_lower"], s["wilson_upper"]), (lo, hi))

    def test_config_errors(self):
        base = make_cfg(engine("a"), engine("b"))

        def bad(mutate):
            cfg = copy.deepcopy(base)
            mutate(cfg)
            with self.assertRaises(usi_match.ConfigError):
                usi_match.validate_config(cfg)

        usi_match.validate_config(copy.deepcopy(base))
        bad(lambda c: c["match"].update(games=3))
        bad(lambda c: c["match"].update(games=0))
        bad(lambda c: c["match"].update(go={"nodes": 10, "byoyomi_ms": 10}))
        bad(lambda c: c["match"].update(go={}))
        bad(lambda c: c["match"].update(pass_threshold=1.5))
        bad(lambda c: c["match"].update(jobs=0))
        bad(lambda c: c["engines"].pop("b"))
        bad(lambda c: c["engines"]["a"].update(command=""))
        bad(lambda c: c.pop("match"))

    def test_main_exit_codes(self):
        with tempfile.TemporaryDirectory() as d:
            cfg_path = os.path.join(d, "c.json")
            with open(cfg_path, "w", encoding="utf-8") as f:
                json.dump(make_cfg(engine("a"), engine("b")), f)
            out = os.path.join(d, "out")
            self.assertEqual(usi_match.main(["--config", cfg_path, "--out", out]), 0)
            # 全局引き分け: 区間が閾値をまたぐので判定保留 -> --require-pass で 3
            self.assertEqual(usi_match.main(["--config", cfg_path, "--out", out, "--require-pass"]), 3)
            self.assertEqual(usi_match.main(["--config", os.path.join(d, "none.json"), "--out", out]), 1)


if __name__ == "__main__":
    unittest.main()
