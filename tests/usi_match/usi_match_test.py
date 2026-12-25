"""usi_match の単体・結合テスト（偽エンジンだけで完結する）。"""

import copy
import json
import os
import random
import sys
import tempfile
import threading
import unittest
from unittest import mock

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
#   "責務": {"ScriptEngine": "開始局面生成用に、用意した応答を順に返す偽の手番エンジン"},
#   "フィールド": {"replies": "先に返す (bestmove, 候補) の列", "default": "列が尽きた後に返す応答", "calls": "go の呼び出し回数"},
#   "処理": ["send は何もしない", "go は replies を先頭から返し、尽きたら default を返す"]
# }
class ScriptEngine:
    def __init__(self, replies, default):
        self.replies = list(replies)
        self.default = default
        self.calls = 0

    # 送信は記録しないので何もしない
    def send(self, text):
        pass

    # 呼び出し回数を数え、次の応答を返す
    def go(self, moves, go_args, wait_s):
        self.calls += 1
        return self.replies.pop(0) if self.replies else self.default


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

    def test_moves_start_with_opening_and_match_plies(self):
        # 結果の moves は opening_moves から始まり、長さが plies と一致する（偽エンジンのみ）
        _, g = self.run_cfg(make_cfg(engine("a"), engine("b"), games=2, max_plies=12))
        self.assertEqual(len(g), 2)
        for x in g:
            self.assertEqual(x["moves"][:len(x["opening_moves"])], x["opening_moves"])
            self.assertEqual(len(x["moves"]), x["plies"])
            self.assertEqual(len(x["moves"]), 12)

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

    # 偽エンジンが setoption の前で終了しても、ハングせず EngineStartError で終わる
    def test_engine_exit_before_setoption(self):
        cfg = usi_match.validate_config(make_cfg(engine("a", "exit_on_setoption"), engine("b")))
        with tempfile.TemporaryDirectory() as d:
            box = {}

            def target():
                try:
                    usi_match.run_match(cfg, d, 1)
                except BaseException as exc:  # 型を検査するため全て受ける
                    box["exc"] = exc

            t = threading.Thread(target=target, daemon=True)
            t.start()
            t.join(60)
            self.assertFalse(t.is_alive(), "run_match がハングしました")
            self.assertIs(type(box.get("exc")), usi_match.EngineStartError)

    # MultiPV の setoption 送信で EngineCrash が出ても EngineStartError に変換される
    def test_setoption_crash_becomes_start_error(self):
        real_send = usi_match.UsiEngine.send

        # 指定の接頭辞で始まる送信だけ EngineCrash にする
        def crashing_send(prefix):
            def send(self_, text):
                if text.startswith(prefix):
                    raise usi_match.EngineCrash("送信できません（試験）")
                return real_send(self_, text)
            return send

        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b")))
        # 開始局面生成（MultiPV 4）の送信
        with mock.patch.object(usi_match.UsiEngine, "send", crashing_send("setoption name MultiPV value 4")):
            with tempfile.TemporaryDirectory() as d:
                with self.assertRaises(usi_match.EngineStartError):
                    usi_match.run_match(cfg, d, 1)
        # 対局中の MultiPV 1 の送信（開始局面は与える）
        with mock.patch.object(usi_match.UsiEngine, "send", crashing_send("setoption name MultiPV value 1")):
            with tempfile.TemporaryDirectory() as d:
                with self.assertRaises(usi_match.EngineStartError):
                    usi_match.play_game(cfg, 0, 0, True, ["7g7f", "2g2f"], random.Random(1), d, threading.Event())

    # 終局手が出た開始局面は作り直し、有効な局面が出たら採用する
    def test_opening_retry_then_success(self):
        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b"), opening_plies=1))
        stub = ScriptEngine([("resign", ["resign"])], ("7g7f", ["7g7f"]))
        moves = usi_match._make_opening({"a": stub, "b": stub}, {"black": "a", "white": "b"},
                                        cfg["match"], random.Random(1))
        self.assertEqual(moves, ["7g7f"])
        self.assertEqual(stub.calls, 2)

    # 作り直しても終局手しか出ない時は、最大回数で EngineStartError
    def test_opening_retry_gives_up(self):
        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b"), opening_plies=1))
        stub = ScriptEngine([], ("win", ["win"]))
        with self.assertRaises(usi_match.EngineStartError):
            usi_match._make_opening({"a": stub, "b": stub}, {"black": "a", "white": "b"},
                                    cfg["match"], random.Random(1))
        self.assertEqual(stub.calls, usi_match.OPENING_RETRY_MAX)

    def test_given_openings_are_used_per_pair(self):
        # 外部の開始局面（openings）は、ペアごとに 2 局とも同じ手列として使われる（乱数で作らない）
        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b"), games=4))
        openings = [["7g7f", "3c3d"], ["2g2f", "8c8d"]]
        with tempfile.TemporaryDirectory() as d:
            usi_match.run_match(cfg, d, 1, openings=openings)
            with open(os.path.join(d, "games.jsonl"), encoding="utf-8") as f:
                games = sorted((json.loads(x) for x in f), key=lambda g: g["game"])
        self.assertEqual([g["opening_moves"] for g in games], [openings[0], openings[0], openings[1], openings[1]])
        for g in games:
            self.assertEqual(g["moves"][:2], g["opening_moves"])

    def test_given_openings_validation(self):
        # 件数の不一致と手列の形式の誤りは、対局を始める前に ConfigError にする
        cfg = usi_match.validate_config(make_cfg(engine("a"), engine("b"), games=4))
        bad_inputs = [
            [["7g7f", "3c3d"]],
            [["7g7f", "3c3d"], ["2g2f", "8c8d"], ["1g1f", "9c9d"]],
            "7g7f",
            [["7g7f", 1], ["2g2f", "8c8d"]],
            [["7g7f"], "2g2f"],
        ]
        with tempfile.TemporaryDirectory() as d:
            for bad in bad_inputs:
                with self.subTest(openings=bad), self.assertRaises(usi_match.ConfigError):
                    usi_match.run_match(cfg, d, 1, openings=bad)
            self.assertFalse(os.path.exists(os.path.join(d, "games.jsonl")))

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
        # opening_plies は max_plies より小さくなければならない（base は max 12, opening 2）
        bad(lambda c: c["match"].update(opening_plies=12))
        bad(lambda c: c["match"].update(opening_plies=13))
        ok = copy.deepcopy(base)
        ok["match"]["opening_plies"] = 11
        usi_match.validate_config(ok)

    # {
    #   "責務": {"test_time_control_config": "time_control と go 項目の組み合わせ検証を確かめる"},
    #   "処理": ["不正な組み合わせを拒否する", "正しい組み合わせを受理する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_time_control_config(self):
        base = make_cfg(engine("a"), engine("b"))

        def check(go, ok):
            cfg = copy.deepcopy(base)
            cfg["match"]["go"] = go
            if ok:
                usi_match.validate_config(cfg)
            else:
                with self.assertRaises(usi_match.ConfigError):
                    usi_match.validate_config(cfg)

        check({"byoyomi_ms": 100}, True)
        check({"time_control": "per_move", "nodes": 10}, True)
        check({"time_control": "per_move", "nodes": 10, "main_time_ms": 100}, False)
        check({"time_control": "per_move", "main_time_ms": 100}, False)
        check({"main_time_ms": 1000, "stop_margin_ms": 100}, True)
        check({"main_time_ms": 1000}, False)
        check({"time_control": "main_time_only", "main_time_ms": 1000, "stop_margin_ms": 0}, False)
        check({"time_control": "per_move", "nodes": 10, "stop_margin_ms": 100}, False)
        check({"time_control": "main_time_only", "main_time_ms": 1000, "stop_margin_ms": 100, "nodes": 10}, True)
        check({"time_control": "main_time_only", "main_time_ms": 1000, "stop_margin_ms": 100, "byoyomi_ms": 10}, False)
        check({"time_control": "main_time_only", "nodes": 10, "stop_margin_ms": 100}, False)
        check({"time_control": "main_time_only", "main_time_ms": 0, "stop_margin_ms": 100}, False)
        check({"time_control": "other", "nodes": 10}, False)

    # {
    #   "責務": {"test_clock_and_go_args": "残り時間の減算・切れ判定と go 引数を確かめる"},
    #   "処理": ["_consume_clock が手番側だけ減らす", "0 以下で切れ", "_go_args が wtime/btime を作る"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_clock_and_go_args(self):
        clocks = {"black": 1000, "white": 1000}
        self.assertFalse(usi_match._consume_clock(clocks, "black", 400))
        self.assertEqual(clocks, {"black": 600, "white": 1000})
        self.assertTrue(usi_match._consume_clock(clocks, "black", 600))
        self.assertTrue(usi_match._consume_clock({"black": 5, "white": 5}, "white", 9))
        match = {"go": {"main_time_ms": 1000}, "timeout_margin_ms": 500}
        args, wait = usi_match._go_args(match, {"black": 700, "white": 300}, "white")
        self.assertEqual(args, "wtime 300 btime 700")
        self.assertAlmostEqual(wait, 0.8)
        match["go"]["nodes"] = 10
        self.assertEqual(usi_match._go_args(match, {"black": 7, "white": 3}, "black")[0], "nodes 10 wtime 3 btime 7")
        self.assertEqual(usi_match._go_args({"go": {"byoyomi_ms": 100}, "timeout_margin_ms": 500})[0], "byoyomi 100")

    # {
    #   "責務": {"test_main_time_only_game_plays_to_end": "持ち時間のみの対局が最後まで進むことを確かめる"},
    #   "処理": ["main_time_only で 2 局対局する", "全局が draw/max_plies で 12 手まで進むことを検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_main_time_only_game_plays_to_end(self):
        _, g = self.run_cfg(make_cfg(engine("a"), engine("b"), games=2, max_plies=12,
                                     go={"time_control": "main_time_only", "main_time_ms": 60000, "stop_margin_ms": 100}))
        self.assertEqual(len(g), 2)
        for x in g:
            self.assertIn(x["reason"], ("draw", "max_plies"))
            self.assertEqual(x["plies"], 12)

    # {
    #   "責務": {"test_per_move_game_plays_to_end": "秒読みの対局が最後まで進むことを確かめる"},
    #   "処理": ["per_move で 2 局対局する", "全局が draw/max_plies で 12 手まで進むことを検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_per_move_game_plays_to_end(self):
        _, g = self.run_cfg(make_cfg(engine("a"), engine("b"), games=2, max_plies=12,
                                     go={"time_control": "per_move", "byoyomi_ms": 1000}))
        self.assertEqual(len(g), 2)
        for x in g:
            self.assertIn(x["reason"], ("draw", "max_plies"))
            self.assertEqual(x["plies"], 12)

    # {
    #   "責務": {"test_time_forfeit_is_loss": "時間切れの対局が負けとして記録されることを確かめる"},
    #   "処理": ["遅いエンジン a を持ち時間 300ms で対局する", "time_forfeit の局が1つ以上あることを検査する", "time_forfeit の局は全て b の勝ちであることを検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_time_forfeit_is_loss(self):
        slow = {"name": "a", "command": sys.executable,
                "args": [FAKE, "--mode", "play", "--at-ply", "0", "--delay-ms", "150"], "options": {}}
        _, g = self.run_cfg(make_cfg(slow, engine("b"), games=2, max_plies=12,
                                     go={"time_control": "main_time_only", "main_time_ms": 300, "stop_margin_ms": 50}))
        forfeits = [x for x in g if x["reason"] == "time_forfeit"]
        self.assertGreaterEqual(len(forfeits), 1)
        for x in forfeits:
            self.assertEqual(x["result"], "b_win")

    # {
    #   "責務": {"test_move_times_on_time_forfeit": "時間切れの局で手ごとの消費時間が記録されることを確かめる"},
    #   "処理": ["遅いエンジン a を持ち時間 300ms で対局する", "time_forfeit の局の最後の手の remaining_after_ms が 0 以下であることを検査する", "全要素の ply 昇順・elapsed_ms の非負整数を検査する", "要素数が plies 以下であることを検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_move_times_on_time_forfeit(self):
        slow = {"name": "a", "command": sys.executable,
                "args": [FAKE, "--mode", "play", "--at-ply", "0", "--delay-ms", "150"], "options": {}}
        _, g = self.run_cfg(make_cfg(slow, engine("b"), games=2, max_plies=12,
                                     go={"time_control": "main_time_only", "main_time_ms": 300, "stop_margin_ms": 50}))
        forfeits = [x for x in g if x["reason"] == "time_forfeit"]
        self.assertGreaterEqual(len(forfeits), 1)
        for x in forfeits:
            mt = x["move_times"]
            self.assertLessEqual(mt[-1]["remaining_after_ms"], 0)
            self.assertEqual([m["ply"] for m in mt], sorted(m["ply"] for m in mt))
            for m in mt:
                self.assertIsInstance(m["elapsed_ms"], int)
                self.assertGreaterEqual(m["elapsed_ms"], 0)
            # 切れた手は plies に数えないため、要素数は plies + 1 以下（上限は max_plies の 12 手）
            self.assertLessEqual(len(mt), x["plies"] + 1)
            self.assertLessEqual(len(mt), 12)

    # {
    #   "責務": {"test_stop_prevents_time_forfeit": "我々が送る stop で、遅いエンジンの時間切れが防がれることを確かめる"},
    #   "処理": ["stop に応じる遅いエンジン（応答 2000ms）を持ち時間 600ms・stop_margin_ms 100 で対局する", "時間切れの局が 0 であることを検査する", "全手で elapsed_ms が budget_ms 以内であることを検査する", "stop を送った手があることを検査する", "stop を無視する同じエンジンでは時間切れになることを対照として検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_stop_prevents_time_forfeit(self):
        def slow(honor):
            args = [FAKE, "--mode", "play", "--at-ply", "0", "--delay-ms", "2000"]
            if honor:
                args.append("--honor-stop")
            return {"name": "a", "command": sys.executable, "args": args, "options": {}}

        go = {"time_control": "main_time_only", "main_time_ms": 600, "stop_margin_ms": 100}
        _, g = self.run_cfg(make_cfg(slow(True), engine("b"), games=2, max_plies=12, timeout_margin_ms=3000, go=go))
        self.assertEqual([x for x in g if x["reason"] == "time_forfeit"], [])
        stopped = 0
        for x in g:
            for m in x["move_times"]:
                self.assertLessEqual(m["elapsed_ms"], m["budget_ms"])
                stopped += 1 if m["stopped"] else 0
        self.assertGreaterEqual(stopped, 1)
        _, g = self.run_cfg(make_cfg(slow(False), engine("b"), games=2, max_plies=12, timeout_margin_ms=3000, go=go))
        self.assertGreaterEqual(len([x for x in g if x["reason"] == "time_forfeit"]), 1)

    # {
    #   "責務": {"test_go_time_matches_clock": "送られた go の時間が、記録した残り時間と整合することを確かめる"},
    #   "処理": ["go の行を記録する偽エンジンで 2 局対局する", "各 go の自分側の時間が、直前の自分の remaining_after_ms と一致することを検査する", "初手は持ち時間そのものであることを検査する", "byoyomi を送っていないことを検査する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_go_time_matches_clock(self):
        with tempfile.TemporaryDirectory() as d:
            log = os.path.join(d, "go.log")
            spy = {"name": "a", "command": sys.executable,
                   "args": [FAKE, "--mode", "play", "--at-ply", "0", "--delay-ms", "30", "--log-go", log], "options": {}}
            go = {"time_control": "main_time_only", "main_time_ms": 5000, "stop_margin_ms": 100}
            _, g = self.run_cfg(make_cfg(spy, engine("b"), games=2, max_plies=12, go=go))
            with open(log, encoding="utf-8") as f:
                lines = [x.split() for x in f.read().splitlines()]
        # 開始局面生成の go（nodes 1000 のみ）を除き、対局の go だけを取る。局は順番に実行される
        game_go = [t for t in lines if "btime" in t]
        pos = 0
        for x in g:
            a_color = "black" if x["a_is_black"] else "white"
            key = "btime" if x["a_is_black"] else "wtime"
            mine = [m for m in x["move_times"] if m["color"] == a_color]
            sent = game_go[pos:pos + len(mine)]
            pos += len(mine)
            self.assertEqual(len(sent), len(mine))
            prev = 5000
            for t, m in zip(sent, mine):
                # 自分側の時間は、直前の自分の手の後の残りと一致する（初手は持ち時間そのもの）
                self.assertEqual(int(t[t.index(key) + 1]), prev)
                self.assertNotIn("byoyomi", t)
                self.assertEqual(m["budget_ms"], prev)
                prev = m["remaining_after_ms"]
            self.assertLess(prev, 5000)
        self.assertEqual(pos, len(game_go))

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

    def test_main_openings_file_errors_exit_1(self):
        # --openings の JSON が壊れている時と件数が合わない時は、対局を始めずに終了コード 1 にする
        with tempfile.TemporaryDirectory() as d:
            cfg_path = os.path.join(d, "c.json")
            with open(cfg_path, "w", encoding="utf-8") as f:
                json.dump(make_cfg(engine("a"), engine("b"), games=4), f)
            out = os.path.join(d, "out")
            broken = os.path.join(d, "broken.json")
            with open(broken, "w", encoding="utf-8") as f:
                f.write("[[\"7g7f\"]")
            self.assertEqual(usi_match.main(["--config", cfg_path, "--out", out, "--openings", broken]), 1)
            wrong_count = os.path.join(d, "count.json")
            with open(wrong_count, "w", encoding="utf-8") as f:
                json.dump([["7g7f"]], f)
            self.assertEqual(usi_match.main(["--config", cfg_path, "--out", out, "--openings", wrong_count]), 1)


if __name__ == "__main__":
    unittest.main()
