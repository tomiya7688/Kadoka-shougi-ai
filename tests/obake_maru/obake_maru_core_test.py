"""おばけ まるの Core 接続（判定器・USI・イベント・記録・基準 AI・gap 分析）を検査する unittest。

Core 判定器（obake_maru_core_judge）を実際に起動する。見つからなければ失敗させる（Issue #203）。
判定器の場所は環境変数 OBAKE_MARU_CORE_JUDGE か build/ で指定する。
"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "obake_maru"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "obake_maru" / "baseline"))

import core_bridge  # noqa: E402
from core_bridge import (  # noqa: E402
    STARTPOS_SFEN,
    CoreJudge,
    maru_move_to_usi,
    position_sfen_from_tokens,
    sfen_to_maru,
)
from maru_analysis import belief_gap_report  # noqa: E402
from maru_decision import MaruRetryState, decide  # noqa: E402
from maru_model import MaruConfig, MaruPosition, Move, generate_candidates, move_key  # noqa: E402
from maru_records import decision_record, rejected_records  # noqa: E402
from random_usi_engine import RandomUsiEngine  # noqa: E402
from usi_engine import ObakeMaruUsiEngine  # noqa: E402


# まるの違法手（桂馬の真っすぐ跳び 7i→7g）を含む局面。7g は空いている。
KNIGHT_SFEN = "4k4/9/9/9/9/9/9/9/2N1K4 b - 1"

# {
#   "責務": {"CoreTestBase": "判定器を1つ起動し、テストの後で閉じる共通の土台"},
#   "補足": ["判定器が無いときは setUpClass で FileNotFoundError になり、テストは失敗する"]
# }
class CoreTestBase(unittest.TestCase):
    core: CoreJudge

    # {
    #   "責務": {"setUpClass": "判定器を起動する"},
    #   "処理": ["CoreJudge を作る"],
    #   "副作用": {"core": "子プロセスを起動する"}
    # }
    @classmethod
    def setUpClass(cls) -> None:
        cls.core = CoreJudge()

    # {
    #   "責務": {"tearDownClass": "判定器を終了させる"},
    #   "処理": ["close を呼ぶ"]
    # }
    @classmethod
    def tearDownClass(cls) -> None:
        cls.core.close()


class JudgeAndBridgeTest(CoreTestBase):
    # {
    #   "責務": {"test_core_judges_legal_and_illegal": "Core が合法手と違法手を正しく判定する"},
    #   "処理": ["7g7f は合法、2i2g（桂馬の真っすぐ跳び）は違法と判定される"]
    # }
    def test_core_judges_legal_and_illegal(self) -> None:
        self.assertTrue(self.core.is_legal(STARTPOS_SFEN, "7g7f"))
        self.assertFalse(self.core.is_legal(STARTPOS_SFEN, "2i2g"))
        self.assertFalse(self.core.is_legal(STARTPOS_SFEN, "5i5e"))

    # {
    #   "責務": {"test_legal_moves_count_startpos": "平手の合法手は 30 手と分かる"},
    #   "処理": ["legal 命令の結果の数を数える"]
    # }
    def test_legal_moves_count_startpos(self) -> None:
        self.assertEqual(len(self.core.legal_moves(STARTPOS_SFEN)), 30)

    # {
    #   "責務": {"test_apply_returns_sfen_and_rejects_illegal": "合法手の適用は SFEN を返し、違法手は None を返す"},
    #   "処理": ["7g7f を適用すると手番が後手になる", "違法手の適用は None"]
    # }
    def test_apply_returns_sfen_and_rejects_illegal(self) -> None:
        after = self.core.apply(STARTPOS_SFEN, "7g7f")
        self.assertIsNotNone(after)
        self.assertIn(" w ", after)
        self.assertIsNone(self.core.apply(STARTPOS_SFEN, "2i2g"))

    # {
    #   "責務": {"test_sfen_to_maru_startpos": "平手の SFEN を、まるの局面（40 枚・持ち駒なし・先手番）へ写す"},
    #   "処理": ["駒の数、持ち駒、手番を確かめる"]
    # }
    def test_sfen_to_maru_startpos(self) -> None:
        position = sfen_to_maru(STARTPOS_SFEN)
        self.assertEqual(len(position.cells), 40)
        self.assertEqual(position.side_to_move, "black")
        self.assertEqual(position.hands, {"black": {}, "white": {}})
        self.assertEqual(position.cells[(5, 9)], ("K", "black"))
        self.assertEqual(position.cells[(5, 1)], ("K", "white"))

    # {
    #   "責務": {"test_sfen_to_maru_hands_and_promotion": "持ち駒の枚数と成駒の見え方（元の駒として見る）を写す"},
    #   "処理": ["2P と 1b の持ち駒を数える", "成駒の +P は P として見る"]
    # }
    def test_sfen_to_maru_hands_and_promotion(self) -> None:
        position = sfen_to_maru("4k4/9/9/9/9/9/9/+P8/4K4 b 2PB 1")
        self.assertEqual(position.cells[(9, 8)], ("P", "black"))
        self.assertEqual(position.hands["black"], {"P": 2, "B": 1})

    # {
    #   "責務": {"test_maru_move_to_usi": "まるの手が USI の文字列になる（移動・成り・打ち）"},
    #   "処理": ["7g7f、2b2a+、P*5e の3形式を確かめる"]
    # }
    def test_maru_move_to_usi(self) -> None:
        self.assertEqual(maru_move_to_usi(Move((7, 7), (7, 6), None, False)), "7g7f")
        self.assertEqual(maru_move_to_usi(Move((2, 2), (2, 1), None, True)), "2b2a+")
        self.assertEqual(maru_move_to_usi(Move(None, (5, 5), "P", False)), "P*5e")

    # {
    #   "責務": {"test_position_tokens_reject_illegal_move": "position 命令の不正な手は ValueError になる"},
    #   "処理": ["2i2g を含む列を渡す"]
    # }
    def test_position_tokens_reject_illegal_move(self) -> None:
        with self.assertRaises(ValueError):
            position_sfen_from_tokens(self.core, ["startpos", "moves", "2i2g"])


class IllegalProposalTest(CoreTestBase):
    # {
    #   "責務": {"test_core_rejects_maru_illegal_proposal_and_keeps_state": "まるが違法手を提案しても Core が拒否し、局面と手番は変わらない"},
    #   "処理": [
    #     "まるの知識の桂馬の真っすぐ跳びが候補にあることを確かめる",
    #     "判定が拒否した場合は局面の SFEN と手番を変えない",
    #     "拒否後に別の候補で合法な手が採用され、通常どおり適用される"
    #   ]
    # }
    def test_core_rejects_maru_illegal_proposal_and_keeps_state(self) -> None:
        position = sfen_to_maru(KNIGHT_SFEN)
        keys = {move_key(m) for m in generate_candidates(position)}
        self.assertIn("79-77", keys)
        sfen_before = KNIGHT_SFEN

        def judge(_pos, move: Move) -> bool:
            return self.core.is_legal(sfen_before, maru_move_to_usi(move))

        result = decide(position, "reject-test", judge, MaruConfig(), MaruRetryState())
        self.assertEqual(result["stop_reason"], "accepted")
        self.assertTrue(any(not p["accepted"] for p in result["proposals"]))
        self.assertEqual(sfen_before, KNIGHT_SFEN)
        self.assertEqual(sfen_to_maru(KNIGHT_SFEN).side_to_move, "black")
        accepted_usi = maru_move_to_usi(
            next(m for m in generate_candidates(position) if move_key(m) == result["move"])
        )
        self.assertTrue(self.core.is_legal(KNIGHT_SFEN, accepted_usi))
        self.assertIsNotNone(self.core.apply(KNIGHT_SFEN, accepted_usi))

    # {
    #   "責務": {"test_rejected_records_have_provenance": "拒否記録は由来（版・seed・局面）と retry_index を持ち、canonical 棋譜へは入らない"},
    #   "処理": ["実判定で得た決定から拒否記録を作る", "accepted が偽で category が illegal であることを確かめる"]
    # }
    def test_rejected_records_have_provenance(self) -> None:
        position = sfen_to_maru(KNIGHT_SFEN)
        calls = [0]

        def reject_first(_p, m: Move) -> bool:
            # 最初の提案だけを拒否し、次の合法な提案で採用させる（拒否記録を1件作るため）。
            calls[0] += 1
            return calls[0] > 1 and self.core.is_legal(KNIGHT_SFEN, maru_move_to_usi(m))

        result = decide(position, "rec-seed", reject_first, MaruConfig())
        self.assertEqual(result["stop_reason"], "accepted")
        usi_of = {move_key(m): maru_move_to_usi(m) for m in generate_candidates(position)}
        records = rejected_records(result, KNIGHT_SFEN, lambda key: usi_of[key])
        self.assertTrue(records)
        for record in records:
            self.assertFalse(record["accepted"])
            self.assertEqual(record["category"], "illegal")
            self.assertEqual(record["stream"], "maru_raw")
            self.assertEqual(record["provenance"]["seed"], "rec-seed")
            self.assertEqual(record["provenance"]["engine"], "obake-maru")
        decision = decision_record(result, KNIGHT_SFEN, usi_of[result["move"]])
        json.dumps(decision, ensure_ascii=False)
        self.assertNotIn("next_position", decision)


class UsiEngineTest(CoreTestBase):
    # {
    #   "責務": {"_engine": "出力を集める USI エンジンを作る"},
    #   "戻り値": {"engine": "ObakeMaruUsiEngine", "lines": "出力の行を集めるリスト"}
    # }
    def _engine(self) -> tuple[ObakeMaruUsiEngine, list[str]]:
        lines: list[str] = []
        return ObakeMaruUsiEngine(self.core, lines.append), lines

    # {
    #   "責務": {"test_usi_handshake_and_bestmove_is_legal": "usi/isready の応答があり、bestmove は Core の合法手"},
    #   "処理": ["usi・isready・position・go を送る", "bestmove が合法手かを Core で確かめる"]
    # }
    def test_usi_handshake_and_bestmove_is_legal(self) -> None:
        engine, lines = self._engine()
        for command in ["usi", "isready", "position startpos moves 7g7f", "go"]:
            self.assertTrue(engine.handle(command))
        self.assertIn("usiok", lines)
        self.assertIn("readyok", lines)
        best = [line for line in lines if line.startswith("bestmove ")][-1].split()[1]
        self.assertTrue(self.core.is_legal(engine.sfen, best))
        self.assertFalse(engine.handle("quit"))

    # {
    #   "責務": {"test_presentation_does_not_change_bestmove": "発話の ON/OFF で着手列が変わらない"},
    #   "処理": ["同じ局面・seed で発話 ON と OFF の bestmove を比べる"]
    # }
    def test_presentation_does_not_change_bestmove(self) -> None:
        results = []
        for enabled in ["true", "false"]:
            engine, lines = self._engine()
            engine.handle(f"setoption name Presentation value {enabled}")
            engine.handle("setoption name Seed value fixed-seed")
            engine.handle("position startpos moves 7g7f 3c3d")
            engine.handle("go")
            results.append([line for line in lines if line.startswith("bestmove ")])
            if enabled == "false":
                self.assertFalse(any(line.startswith("info string utterance") for line in lines))
        self.assertEqual(results[0], results[1])

    # {
    #   "責務": {"test_own_piece_captured_event": "自駒が取られたとき、ひどいのだ！ の発話イベントを出す"},
    #   "処理": ["白番で一度 go し、その後に先手が白の飛車を取る局面で go する", "イベントの発話を確かめる"]
    # }
    def test_own_piece_captured_event(self) -> None:
        engine, lines = self._engine()
        engine.handle("position startpos moves 7g7f")
        engine.handle("go")
        engine.handle("position startpos moves 7g7f 3c3d 8h2b+")
        del lines[:]
        engine.handle("go")
        self.assertIn("info string utterance own_piece_captured ひどいのだ！", lines)

    # {
    #   "責務": {"test_win_loss_events": "gameover の勝敗が、指定の3セリフのうち対応する発話になる"},
    #   "処理": ["gameover win と lose を送り、発話を確かめる", "draw では発話しない"]
    # }
    def test_win_loss_events(self) -> None:
        engine, lines = self._engine()
        engine.handle("gameover win")
        engine.handle("gameover lose")
        engine.handle("gameover draw")
        self.assertIn("info string utterance win 勝ったのだ！まるつよいのだ！", lines)
        self.assertIn("info string utterance loss 負けたのだ！しょんぼりなのだ...", lines)
        self.assertEqual(len(lines), 2)

    # {
    #   "責務": {"test_trace_log_records_decision_and_rejections": "TraceLog に決定記録と拒否記録が JSON 行で残る"},
    #   "処理": ["一時ファイルへ TraceLog を向けて go する", "決定記録が1行、拒否記録が0以上あることを確かめる"]
    # }
    def test_trace_log_records_decision_and_rejections(self) -> None:
        engine, _lines = self._engine()
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "trace.jsonl"
            engine.handle(f"setoption name TraceLog value {path}")
            engine.handle("position startpos")
            engine.handle("go")
            records = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(records[0]["schema"], "obake_maru.decision_record.v1")
        self.assertEqual(records[0]["stream"], "maru_raw")
        self.assertEqual(records[0]["ply"], 1)
        self.assertTrue(all(r["schema"] == "obake_maru.rejected_action.v1" for r in records[1:]))


class RandomBaselineTest(CoreTestBase):
    # {
    #   "責務": {"test_random_baseline_plays_legal_moves": "基準 AI の bestmove は Core の合法手"},
    #   "処理": ["同じ局面で go し、bestmove が合法手か確かめる", "同じ seed なら同じ手になる"]
    # }
    def test_random_baseline_plays_legal_moves(self) -> None:
        lines: list[str] = []
        engine = RandomUsiEngine(self.core, lines.append)
        engine.handle("position startpos moves 7g7f 3c3d")
        engine.handle("go")
        best = lines[-1].split()[1]
        self.assertTrue(self.core.is_legal(engine.sfen, best))
        again: list[str] = []
        other = RandomUsiEngine(self.core, again.append)
        other.handle("position startpos moves 7g7f 3c3d")
        other.handle("go")
        self.assertEqual(lines, again)


class BeliefGapTest(unittest.TestCase):
    # {
    #   "責務": {"test_belief_gap_flags_hard_negative": "まるの最上位の手が評価の最善より大きく悪ければ hard_negative になる"},
    #   "処理": ["まるの最上位の手の評価を低く与え、hard_negative が立つことを確かめる", "評価が近ければ立たないことを確かめる"]
    # }
    def test_belief_gap_flags_hard_negative(self) -> None:
        traces = [
            {"move": "a", "total": 2.0, "order": 0},
            {"move": "b", "total": 1.0, "order": 1},
        ]
        report = belief_gap_report(traces, {"a": -800, "b": 50}, cp_gap=300)
        self.assertTrue(report["hard_negative"])
        self.assertEqual(report["top_move"], "a")
        self.assertEqual(report["teacher_best_cp"], 50)
        close = belief_gap_report(traces, {"a": 0, "b": 50}, cp_gap=300)
        self.assertFalse(close["hard_negative"])


class TieBreakTest(unittest.TestCase):
    # {
    #   "責務": {"test_equal_scores_pick_generation_order": "全特徴を0にして同点にすると、生成順の先頭の手が選ばれる"},
    #   "処理": ["全ての加点と揺らぎを0、予算を十分にする", "全候補を合法とする判定で決定し、先頭の候補と一致することを確かめる"],
    #   "補足": ["同点は生成順で決めるという決定規則を固定する（Issue #203 の検査項目）"]
    # }
    def test_equal_scores_pick_generation_order(self) -> None:
        zero = MaruConfig(
            budget_steps=10000,
            fruit_fire_permille=0,
            noise_amplitude_milli=0,
            capture_bonus=0.0,
            promotion_bonus=0.0,
            attack_bonus=0.0,
            forward_bonus=0.0,
            abundance_per_piece=0.0,
            scarcity_bonus=0.0,
            king_pressure_bonus=0.0,
            self_loss_penalty=0.0,
        )
        position = sfen_to_maru(STARTPOS_SFEN)
        result = decide(position, "tie", lambda _p, _m: True, zero)
        first = move_key(generate_candidates(position)[0])
        self.assertEqual(result["move"], first)
        self.assertEqual(result["stop_reason"], "accepted")


if __name__ == "__main__":
    unittest.main()
