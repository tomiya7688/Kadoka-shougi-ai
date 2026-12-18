"""おばけ かどかを、Core の GameJudge（kadoka_core_oracle）・Runtime 契約・まるに接続した検査。

kadoka_core_oracle が無い環境では Core 接続の検査を飛ばす（環境変数 KADOKA_CORE_ORACLE で場所を指定する）。
"""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "obake_kadoka"))

from kadoka_core import KadokaConfig, KadokaError, KadokaPlayer  # noqa: E402
from kadoka_league import RandomOpponent, play_game, run_baseline, write_games_jsonl, write_rejected_jsonl  # noqa: E402
from kadoka_maru_adapter import MaruOpponent, load_maru_modules, maru_move_to_usi, sfen_to_maru  # noqa: E402
from kadoka_oracle import STARTPOS_SFEN, CoreProcessOracle, find_oracle_binary  # noqa: E402
from kadoka_presentation import KadokaPresenter  # noqa: E402
from kadoka_runtime_player import RuntimeSession, serve, usi_to_frame  # noqa: E402

# 詰みの局面（後手の玉 9a に先手の金 9b と香 9c）。後手番で、合法手が無く先手の勝ち。
MATE_SFEN = "k8/G8/L8/9/9/9/9/9/8K w - 1"


# {
#   "責務": {"oracle_available": "kadoka_core_oracle が使える環境かを返す"},
#   "戻り値": {"available": "見つかれば True"}
# }
def oracle_available() -> bool:
    try:
        find_oracle_binary()
        return True
    except KadokaError:
        return False


@unittest.skipUnless(oracle_available(), "kadoka_core_oracle が無いため飛ばす")
class CoreConnectionTest(unittest.TestCase):
    # {
    #   "責務": {"test_legal_judge_and_next": "Core の合法手数・拒否・次の局面・終局が、かどかの接続点から取れることを確かめる"},
    #   "処理": ["平手の合法手が 30 手", "違法手は拒否", "合法手で次の局面へ進む", "詰みの局面で先手の勝ちが返る"],
    #   "副作用": {}
    # }
    def test_legal_judge_and_next(self) -> None:
        with CoreProcessOracle() as oracle:
            self.assertEqual(len(oracle.legal_moves(STARTPOS_SFEN)), 30)
            self.assertFalse(oracle.judge(STARTPOS_SFEN, "7g7e"))
            self.assertTrue(oracle.judge(STARTPOS_SFEN, "7g7f"))
            self.assertTrue(oracle.next_sfen(STARTPOS_SFEN, "7g7f").endswith(" 2"))
            self.assertIsNone(oracle.outcome(STARTPOS_SFEN))
            self.assertEqual(oracle.outcome(MATE_SFEN), "black_win")
            self.assertEqual(oracle.last_reason, "checkmate")
            with self.assertRaises(KadokaError):
                oracle.next_sfen(STARTPOS_SFEN, "7g7e")

    # {
    #   "責務": {"test_repetition_is_judged_by_core_history": "同じ局面の繰り返し（千日手）を Core の履歴が判定することを確かめる"},
    #   "処理": ["玉だけの局面で往復を繰り返す", "引き分けの千日手が返ることを確かめる"],
    #   "副作用": {}
    # }
    def test_repetition_is_judged_by_core_history(self) -> None:
        sfen = "4k4/9/9/9/9/9/9/9/4K4 b - 1"
        cycle = ["5i5h", "5a5b", "5h5i", "5b5a"]
        with CoreProcessOracle() as oracle:
            outcome = None
            for _ in range(6):
                for usi in cycle:
                    if oracle.outcome(sfen) is not None:
                        break
                    sfen = oracle.next_sfen(sfen, usi)
            outcome = oracle.outcome(sfen)
            self.assertEqual(outcome, "draw")
            self.assertEqual(oracle.last_reason, "repetition")

    # {
    #   "責務": {"test_game_is_reproducible_and_all_moves_legal": "同じ seed の対局が再現し、棋譜の全手が Core に受理され、拒否が棋譜へ混入しないことを確かめる"},
    #   "処理": ["同じ条件で 2 局指す", "棋譜が一致することを確かめる", "棋譜を Core で再生して全手が合法であることを確かめる", "拒否の記録が棋譜に入っていないことを確かめる"],
    #   "副作用": {}
    # }
    def test_game_is_reproducible_and_all_moves_legal(self) -> None:
        with CoreProcessOracle() as oracle:
            games = []
            for _ in range(2):
                player = KadokaPlayer(KadokaConfig(seed=11))
                games.append(play_game(player, RandomOpponent(11), oracle, STARTPOS_SFEN, True, "g-real", 80)["game"])
            self.assertEqual(games[0]["moves"], games[1]["moves"])
            self.assertGreater(games[0]["illegal_reports"], 0)
            sfen = STARTPOS_SFEN
            for usi in games[0]["moves"]:
                self.assertTrue(oracle.judge(sfen, usi))
                sfen = oracle.next_sfen(sfen, usi)
            rejected_keys = {e["candidate"]["key"] for e in games[0]["rejected"]}
            self.assertEqual(len(games[0]["legal"]), games[0]["kadoka_turns"])
            self.assertTrue(rejected_keys)

    # {
    #   "責務": {"test_presentation_does_not_change_moves": "表示の ON/OFF で、Core 上の着手列が変わらないことを確かめる"},
    #   "処理": ["表示 OFF と ON で同じ seed の対局を指す", "棋譜が一致することを確かめる"],
    #   "副作用": {}
    # }
    def test_presentation_does_not_change_moves(self) -> None:
        with CoreProcessOracle() as oracle:
            moves = []
            for presentation in (False, True):
                player = KadokaPlayer(KadokaConfig(seed=3, presentation_enabled=presentation))
                moves.append(play_game(player, RandomOpponent(3), oracle, STARTPOS_SFEN, False, "g-pres", 60)["game"]["moves"])
            self.assertEqual(moves[0], moves[1])

    # {
    #   "責務": {"test_baseline_records_seats_seeds_and_sidecars": "baseline が先後・複数 seed・版を記録し、拒否を別ファイルへ書けることを確かめる"},
    #   "処理": ["2 seed・各 2 局で baseline を回す", "先後の両方が数えられ、versions が入ることを確かめる", "games.jsonl に拒否が入らず rejected.jsonl に入ることを確かめる"],
    #   "副作用": {"一時ファイル": "テスト用の一時ディレクトリに書く"}
    # }
    def test_baseline_records_seats_seeds_and_sidecars(self) -> None:
        with CoreProcessOracle() as oracle:
            result = run_baseline(KadokaConfig(seed=1), oracle, STARTPOS_SFEN, 2, 60, seeds=[1, 2])
        stats = result["summary"]["random"]
        self.assertEqual(stats["games"], 4)
        self.assertEqual(sum(stats["as_black"].values()), 2)
        self.assertEqual(sum(stats["as_white"].values()), 2)
        self.assertEqual(result["seeds"], [1, 2])
        self.assertIn("random", result["opponent_versions"])
        with tempfile.TemporaryDirectory() as tmp:
            games_path, rejected_path = Path(tmp) / "g.jsonl", Path(tmp) / "r.jsonl"
            write_games_jsonl(stats["records"], games_path)
            written = write_rejected_jsonl(stats["records"], rejected_path)
            self.assertGreater(written, 0)
            for line in games_path.read_text(encoding="utf-8").splitlines():
                self.assertEqual(set(json.loads(line)), {"moves", "result", "reason", "plies"})
            first = json.loads(rejected_path.read_text(encoding="utf-8").splitlines()[0])
            self.assertEqual(first["provenance"]["generator"], "obake_kadoka")
            self.assertIn("seed", first["provenance"])

    # {
    #   "責務": {"test_random_baseline_is_beaten": "完全ランダムに対し、複数 seed・先後入れ替えで勝ちが負けを明確に上回ることを確かめる"},
    #   "処理": ["3 seed・各 8 局で対局する", "勝ちが負けの 2 倍以上であることを確かめる"],
    #   "補足": "合否の閾値は実測後に決める（#216）。ここは壊れていないことの目安で、棋力目標の判定ではない"
    # }
    def test_random_baseline_is_beaten(self) -> None:
        with CoreProcessOracle() as oracle:
            result = run_baseline(KadokaConfig(seed=1), oracle, STARTPOS_SFEN, 8, 512, seeds=[1, 2, 3])
        stats = result["summary"]["random"]
        self.assertGreaterEqual(stats["win"], 2 * max(1, stats["lose"]))


@unittest.skipUnless(oracle_available(), "kadoka_core_oracle が無いため飛ばす")
class LeagueCliTest(unittest.TestCase):
    # {
    #   "責務": {"test_cli_writes_summary_games_rejected_and_dataset": "CLI が summary・棋譜・拒否の記録・Dataset Registry の形を書くことを確かめる"},
    #   "処理": ["2 局・1 seed で CLI を実行する", "各ファイルが作られ、manifest に生成元の版が入ることを確かめる"],
    #   "副作用": {"一時ファイル": "テスト用の一時ディレクトリに書く"}
    # }
    def test_cli_writes_summary_games_rejected_and_dataset(self) -> None:
        import contextlib
        import io

        from kadoka_league_cli import main

        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "out"
            with contextlib.redirect_stdout(io.StringIO()):
                code = main(["--games", "2", "--seeds", "1", "--max-plies", "40", "--out-dir", str(out), "--dataset-id", "kadoka-cli-test", "--license", "test-only"])
            self.assertEqual(code, 0)
            summary = json.loads((out / "summary.json").read_text(encoding="utf-8"))
            self.assertEqual(summary["seeds"], [1])
            self.assertTrue((out / "games_random.jsonl").is_file())
            self.assertTrue((out / "rejected_random.jsonl").is_file())
            manifests = list((out / "dataset").rglob("*.json"))
            self.assertTrue(manifests)
            self.assertIn("obake_kadoka", "".join(path.read_text(encoding="utf-8") for path in manifests))


class RuntimeSessionTest(unittest.TestCase):
    # {
    #   "責務": {"test_same_sfen_is_rejection_and_next_is_acceptance": "同じ局面の再要求を拒否、進んだ局面を受理と読むことを確かめる"},
    #   "処理": ["同じ局面を 2 回送ると提案が変わり、拒否が記憶に入る", "進んだ局面を送ると受理が記憶に入る"],
    #   "副作用": {}
    # }
    def test_same_sfen_is_rejection_and_next_is_acceptance(self) -> None:
        session = RuntimeSession(KadokaConfig(seed=2, distraction_enabled=False))
        first = session.decide(STARTPOS_SFEN)
        second = session.decide(STARTPOS_SFEN)
        self.assertNotEqual(first[0], second[0])
        outcomes = [e.get("outcome") for e in session.player.trace]
        self.assertEqual(outcomes[0], "illegal")
        moved = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2"
        session.decide(moved)
        self.assertEqual(session.player.trace[1]["outcome"], "accepted")

    # {
    #   "責務": {"test_new_game_resets_memory": "手数が戻ったら新規対局として一局限定の記憶を空にすることを確かめる"},
    #   "処理": ["拒否を覚えさせてから手数の戻った局面を送る", "記憶が空になることを確かめる"],
    #   "副作用": {}
    # }
    def test_new_game_resets_memory(self) -> None:
        session = RuntimeSession(KadokaConfig(seed=2, distraction_enabled=False))
        session.decide(STARTPOS_SFEN)
        session.decide(STARTPOS_SFEN)
        self.assertTrue(session.player.memory.snapshot())
        session.decide("lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2")
        session.decide(STARTPOS_SFEN)
        self.assertEqual(len(session.player.trace), 1)

    # {
    #   "責務": {"test_frame_protocol": "行プロトコルの要求から result・move・end の応答が返ることを確かめる"},
    #   "処理": ["request を流し込む", "result と move と end が出ることを確かめる", "相互持将棋の申し出は decline"],
    #   "副作用": {}
    # }
    def test_frame_protocol(self) -> None:
        import io

        out = io.StringIO()
        text = f"request 1\nsfen {STARTPOS_SFEN}\ntime_ms none\nend\nrequest 2\ninteraction mutual_impasse_offer\nsfen {STARTPOS_SFEN}\nend\n"
        serve(RuntimeSession(KadokaConfig(seed=2)), io.StringIO(text), out)
        lines = out.getvalue().splitlines()
        self.assertEqual(lines[0], "result 1")
        self.assertTrue(lines[1].startswith("move "))
        self.assertIn("agreement decline", lines)
        self.assertEqual(usi_to_frame("7g7f"), "move normal 7 7 7 6 0")
        self.assertEqual(usi_to_frame("2c2b+"), "move normal 2 3 2 2 1")
        self.assertEqual(usi_to_frame("P*5e"), "move drop P 5 5")


class PresentationEventTest(unittest.TestCase):
    # {
    #   "責務": {"test_events_on_off_and_results": "表示 ON で「ここ」・注意・画像・勝敗の台詞が出て、OFF では何も出ないことを確かめる"},
    #   "処理": ["拒否と受理の trace から出来事を作る", "OFF では空であることを確かめる", "勝ち・負けの台詞を確かめる"],
    #   "副作用": {}
    # }
    def test_events_on_off_and_results(self) -> None:
        entries = [
            {"outcome": "illegal", "reasons": ["can_capture", "selected_here"]},
            {"outcome": "accepted", "reasons": ["selected_here"]},
        ]
        on = KadokaPresenter(True)
        kinds = [event["kind"] for event in on.turn_events(entries)]
        self.assertIn("illegal_notice", kinds)
        self.assertIn({"kind": "speech", "text": "ここ"}, on.turn_events(entries))
        self.assertEqual(on.turn_events(entries)[-1], {"kind": "image", "visible": True})
        self.assertEqual(on.result_event("win")["text"], "かった うれしい")
        self.assertEqual(on.result_event("lose")["text"], "まけた")
        off = KadokaPresenter(False)
        self.assertEqual(off.turn_events(entries), [])
        self.assertIsNone(off.result_event("win"))


@unittest.skipUnless(load_maru_modules() is not None, "まる（tools/obake_maru か KADOKA_MARU_DIR）が無いため飛ばす")
class MaruAdapterTest(unittest.TestCase):
    # {
    #   "責務": {"test_sfen_and_usi_conversion": "SFEN から まるの局面への変換と、まるの手から USI への変換を確かめる"},
    #   "処理": ["平手の駒数と手番を確かめる", "打ち・成りの USI 文字列を確かめる"],
    #   "副作用": {}
    # }
    def test_sfen_and_usi_conversion(self) -> None:
        _decision, model = load_maru_modules()
        position = sfen_to_maru(STARTPOS_SFEN, model)
        self.assertEqual(len(position.cells), 40)
        self.assertEqual(position.side_to_move, "black")
        self.assertEqual(maru_move_to_usi(model.Move(None, (5, 5), "P", False)), "P*5e")
        self.assertEqual(maru_move_to_usi(model.Move((2, 3), (2, 2), None, True)), "2c2b+")

    # {
    #   "責務": {"test_maru_plays_one_turn_through_core": "まるが Core の拒否を受けつつ 1 手を決められることを確かめる"},
    #   "処理": ["まるに平手の 1 手を決めさせる", "Core が受理する手であることを確かめる"],
    #   "副作用": {}
    # }
    @unittest.skipUnless(oracle_available(), "kadoka_core_oracle が無いため飛ばす")
    def test_maru_plays_one_turn_through_core(self) -> None:
        with CoreProcessOracle() as oracle:
            opponent = MaruOpponent(1, 60)
            opponent.begin_game("t")
            usi = opponent.choose(STARTPOS_SFEN, oracle)
            self.assertIsNotNone(usi)
            self.assertTrue(oracle.judge(STARTPOS_SFEN, usi))


if __name__ == "__main__":
    unittest.main()
