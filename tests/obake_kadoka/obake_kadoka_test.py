"""おばけ かどか（tools/obake_kadoka）の候補生成・脳内・拒否時の再提出・一局限定の記憶・無駄な推論・表示の分離・ベンチマークを検査する unittest。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import unittest
from pathlib import Path

# tools/obake_kadoka を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "obake_kadoka"))

import kadoka_benchmark  # noqa: E402
import kadoka_core  # noqa: E402
from kadoka_core import (  # noqa: E402
    DISTRACTION_EVENTS,
    EpisodeMemory,
    KadokaConfig,
    KadokaError,
    KadokaPlayer,
    best_of,
    build_provenance,
    perceive_candidates,
    score_candidate,
    split_telemetry,
    validate_board,
)
from kadoka_presentation import KadokaPresenter  # noqa: E402


# {
#   "責務": {"small_board": "玉だけの盤に、玉・飛車・歩を置いた小さな盤面を返す"},
#   "処理": ["自分の玉・飛車と、相手の玉・歩を置く"],
#   "戻り値": {"board": "マス名から {side, kind} への辞書"},
#   "副作用": {}
# }
def small_board() -> dict:
    return {
        "5i": {"side": "self", "kind": "king"},
        "5a": {"side": "enemy", "kind": "king"},
        "2e": {"side": "self", "kind": "rook"},
        "2b": {"side": "enemy", "kind": "pawn"},
    }


# {
#   "責務": {"play_game": "初期配置で指定手番数を進め、偶数手番は一度拒否してから刺し直す"},
#   "処理": ["対局を始める", "手番ごとに提案し、偶数手番は拒否して刺し直す", "提案列を集める"],
#   "引数": {"config": "KadokaConfig", "turns": "手番の数"},
#   "戻り値": {"proposals": "提案の列（None を含む）", "player": "KadokaPlayer"},
#   "副作用": {}
# }
def play_game(config: KadokaConfig, turns: int) -> dict:
    player = KadokaPlayer(config)
    player.new_game("game-1")
    board = kadoka_benchmark.starting_board()
    proposals = []
    for turn in range(turns):
        player.begin_turn({"board": board}, turn)
        action = player.propose()
        proposals.append(action)
        if action is None:
            continue
        if turn % 2 == 0:
            player.report(False)
            second = player.propose()
            proposals.append(second)
            if second is None:
                continue
            player.report(True)
        else:
            player.report(True)
    return {"proposals": proposals, "player": player}


class CandidateGenerationTest(unittest.TestCase):
    # {
    #   "責務": {"test_perceive_uses_board_only": "合法手一覧を使わず、盤面だけから粗い候補を作ることを確かめる"},
    #   "処理": ["盤面から候補を作る", "遮蔽物を越える移動が候補に入ることを確かめる"],
    #   "副作用": {}
    # }
    def test_perceive_uses_board_only_and_ignores_occlusion(self) -> None:
        board = {
            "5e": {"side": "self", "kind": "rook"},
            "5d": {"side": "self", "kind": "pawn"},
            "5i": {"side": "self", "kind": "king"},
            "5a": {"side": "enemy", "kind": "king"},
        }
        perceived = perceive_candidates(board)
        keys = {c["key"] for c in perceived["candidates"]}
        self.assertIn("5e5c", keys)
        self.assertNotIn("5e5d", keys)
        self.assertEqual(perceived["mobility"]["5e"] >= 5, True)

    # {
    #   "責務": {"test_can_capture_reason": "相手駒が見える候補に can_capture が付くことを確かめる"},
    #   "処理": ["小さな盤で候補を作る", "取れる候補の採点 reason を確かめる"],
    #   "副作用": {}
    # }
    def test_can_capture_reason(self) -> None:
        perceived = perceive_candidates(small_board())
        target = next(c for c in perceived["candidates"] if c["key"] == "2e2b")
        self.assertTrue(target["capture"])
        scored = score_candidate(target, perceived["mobility"], EpisodeMemory(), 0.0, 0.99)
        self.assertIn("can_capture", scored["reasons"])

    # {
    #   "責務": {"test_many_places_reason": "移動先が多い駒の候補に many_places が付くことを確かめる"},
    #   "処理": ["飛車が中央にいる盤で候補を作る", "many_places の採点 reason を確かめる"],
    #   "副作用": {}
    # }
    def test_many_places_reason(self) -> None:
        board = {
            "5e": {"side": "self", "kind": "rook"},
            "5i": {"side": "self", "kind": "king"},
            "5a": {"side": "enemy", "kind": "king"},
        }
        perceived = perceive_candidates(board)
        rook_candidate = next(c for c in perceived["candidates"] if c["from"] == "5e")
        scored = score_candidate(rook_candidate, perceived["mobility"], EpisodeMemory(), 0.0, 0.99)
        self.assertIn("many_places", scored["reasons"])

    # {
    #   "責務": {"test_validate_board_rejects_bad_input": "盤面の不正（未知の駒・マス名）を拒否することを確かめる"},
    #   "処理": ["未知の駒の種類を入れて例外を確かめる", "不正なマス名を入れて例外を確かめる"],
    #   "副作用": {}
    # }
    def test_validate_board_rejects_bad_input(self) -> None:
        with self.assertRaises(KadokaError):
            validate_board({"5e": {"side": "self", "kind": "dragon_king_x"}})
        with self.assertRaises(KadokaError):
            validate_board({"5z": {"side": "self", "kind": "rook"}})


class BrainAndRetryTest(unittest.TestCase):
    # {
    #   "責務": {"test_selected_here_reason_in_trace": "選んだ候補に selected_here が付いて記録されることを確かめる"},
    #   "処理": ["初期配置で提案を 1 つ出す", "trace の理由の末尾を確かめる"],
    #   "副作用": {}
    # }
    def test_selected_here_reason_in_trace(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=7, distraction_enabled=False))
        player.new_game("g")
        player.begin_turn({"board": kadoka_benchmark.starting_board()}, 0)
        action = player.propose()
        self.assertIsNotNone(action)
        self.assertEqual(player.trace[-1]["reasons"][-1], "selected_here")

    # {
    #   "責務": {"test_same_seed_same_proposals": "同じ seed と同じ入力なら提案列が同じになることを確かめる"},
    #   "処理": ["同じ設定で 2 回対局を回す", "提案列を比べる"],
    #   "副作用": {}
    # }
    def test_same_seed_same_proposals(self) -> None:
        config = KadokaConfig(seed=11, distraction_rate=0.5)
        first = play_game(config, 12)["proposals"]
        second = play_game(config, 12)["proposals"]
        self.assertEqual(first, second)

    # {
    #   "責務": {"test_illegal_keeps_board_and_never_resubmits": "拒否で盤面が変わらず、同じ候補を再提出しないことを確かめる"},
    #   "処理": ["盤面の写しを作る", "拒否を retry_limit 回返して提案列を集める", "盤面不変・重複なし・上限後 None を確かめる"],
    #   "副作用": {}
    # }
    def test_illegal_keeps_board_and_never_resubmits(self) -> None:
        board = kadoka_benchmark.starting_board()
        original = copy.deepcopy(board)
        player = KadokaPlayer(KadokaConfig(seed=5, distraction_enabled=False, retry_limit=3))
        player.new_game("g")
        player.begin_turn({"board": board}, 0)
        keys = []
        for _ in range(player.config.retry_limit):
            action = player.propose()
            self.assertIsNotNone(action)
            keys.append(action["key"])
            player.report(False)
        self.assertEqual(len(keys), len(set(keys)))
        self.assertIsNone(player.propose())
        self.assertEqual(board, original)
        self.assertEqual(player.trace[-1]["stop_reason"], "retry_limit")

    # {
    #   "責務": {"test_report_requires_pending_proposal": "判定待ちの提案が無いときの report を拒否することを確かめる"},
    #   "処理": ["提案前に report を呼んで例外を確かめる"],
    #   "副作用": {}
    # }
    def test_report_requires_pending_proposal(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=1))
        player.new_game("g")
        player.begin_turn({"board": small_board()}, 0)
        with self.assertRaises(KadokaError):
            player.report(True)

    # {
    #   "責務": {"test_call_order_errors": "対局・手番の呼び出し順の誤りを拒否することを確かめる"},
    #   "処理": ["new_game 前の begin_turn と、begin_turn 前の propose を確かめる"],
    #   "副作用": {}
    # }
    def test_call_order_errors(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=1))
        with self.assertRaises(KadokaError):
            player.begin_turn({"board": small_board()}, 0)
        player.new_game("g")
        with self.assertRaises(KadokaError):
            player.propose()


class EpisodeMemoryTest(unittest.TestCase):
    # {
    #   "責務": {"test_negative_experience_recorded": "IllegalMove の経験が負の見立てとして記録されることを確かめる"},
    #   "処理": ["拒否を 1 回記録する", "同じ見立ての減点が負になることを確かめる"],
    #   "副作用": {}
    # }
    def test_negative_experience_recorded(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=2, distraction_enabled=False))
        player.new_game("g")
        player.begin_turn({"board": small_board()}, 0)
        action = player.propose()
        self.assertIsNotNone(action)
        record = player.report(False)
        self.assertEqual(record["cause"], "illegal")
        key = player.trace[-1]["candidate"]["direction"]
        self.assertEqual(player.memory.snapshot()[key]["reject"], 1)
        self.assertLess(player.memory.adjustment(key, 0.99)["value"], 0)

    # {
    #   "責務": {"test_positive_experience_recorded": "受理の経験が正の見立てとして記録されることを確かめる"},
    #   "処理": ["受理を 1 回記録する", "同じ見立ての加点が正になることを確かめる"],
    #   "副作用": {}
    # }
    def test_positive_experience_recorded(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=2, distraction_enabled=False))
        player.new_game("g")
        player.begin_turn({"board": small_board()}, 0)
        player.propose()
        player.report(True)
        key = player.trace[-1]["candidate"]["direction"]
        self.assertEqual(player.memory.snapshot()[key]["success"], 1)
        self.assertGreater(player.memory.adjustment(key, 0.99)["value"], 0)

    # {
    #   "責務": {"test_memory_reset_on_new_game_and_end": "新規対局と終局で記憶が空へ戻ることを確かめる"},
    #   "処理": ["記憶を作る", "終局後と新規対局後に空か確かめる"],
    #   "副作用": {}
    # }
    def test_memory_reset_on_new_game_and_end(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=3, distraction_enabled=False))
        player.new_game("g1")
        player.begin_turn({"board": small_board()}, 0)
        player.propose()
        player.report(False)
        self.assertNotEqual(player.memory.snapshot(), {})
        self.assertEqual(player.end_game("lose"), "lose")
        self.assertEqual(player.memory.snapshot(), {})
        player.new_game("g2")
        player.begin_turn({"board": small_board()}, 0)
        player.propose()
        player.report(False)
        player.new_game("g3")
        self.assertEqual(player.memory.snapshot(), {})

    # {
    #   "責務": {"test_memory_update_in_trace_and_hits_next_turn": "記憶の更新が trace に残り、次の手番の採点に効くことを確かめる"},
    #   "処理": ["拒否後の trace の memory_update を確かめる", "同じ見立ての候補を採点して memory_hits が付くことを確かめる"],
    #   "副作用": {}
    # }
    def test_memory_update_in_trace_and_hits_next_turn(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=4, distraction_enabled=False))
        player.new_game("g")
        player.begin_turn({"board": small_board()}, 0)
        player.propose()
        player.report(False)
        self.assertEqual(player.trace[0]["outcome"], "illegal")
        self.assertEqual(player.trace[0]["memory_update"]["cause"], "illegal")
        player.begin_turn({"board": small_board()}, 1)
        perceived = perceive_candidates(small_board())
        same_direction = [
            c for c in perceived["candidates"] if c["direction"] == player.trace[0]["candidate"]["direction"]
        ]
        self.assertTrue(same_direction)
        scored = score_candidate(same_direction[0], perceived["mobility"], player.memory, 0.0, 0.99)
        self.assertEqual(len(scored["memory_hits"]), 1)
        self.assertEqual(scored["memory_hits"][0]["reject"], 1)

    # {
    #   "責務": {"test_best_of_is_deterministic_on_ties": "同点の候補がマス名の順で決まることを確かめる"},
    #   "処理": ["同じ乱数の候補を 2 つ並べ、先頭が同じ結果になることを確かめる"],
    #   "副作用": {}
    # }
    def test_best_of_is_deterministic_on_ties(self) -> None:
        board = {"5i": {"side": "self", "kind": "gold"}, "5a": {"side": "enemy", "kind": "king"}}
        perceived = perceive_candidates(board)
        draws = [(0.0, 0.99)] * len(perceived["candidates"])
        indices = list(range(len(perceived["candidates"])))
        first = best_of(perceived["candidates"], indices, perceived["mobility"], EpisodeMemory(), draws)
        second = best_of(perceived["candidates"], indices[::-1], perceived["mobility"], EpisodeMemory(), draws)
        self.assertEqual(first["candidate"]["key"], second["candidate"]["key"])


class DistractionTest(unittest.TestCase):
    # {
    #   "責務": {"test_distraction_reproducible_with_seed": "同じ seed なら無駄な推論の発生手番と種類が同じになることを確かめる"},
    #   "処理": ["発生率 1 の設定で 2 回の手番列を回す", "発生の列を比べ、種類が既知の reason であることを確かめる"],
    #   "副作用": {}
    # }
    def test_distraction_reproducible_with_seed(self) -> None:
        config = KadokaConfig(seed=9, distraction_rate=1.0)
        first = [e["distraction"] for e in play_game(config, 10)["player"].trace]
        second = [e["distraction"] for e in play_game(config, 10)["player"].trace]
        self.assertEqual(first, second)
        for event in first:
            self.assertIn(event["reason"], DISTRACTION_EVENTS)

    # {
    #   "責務": {"test_distraction_budget_impact": "無駄な推論が検討 budget を軽微に減らすことを確かめる"},
    #   "処理": ["発生率 1、影響 1 の設定で trace の候補数の上限を確かめる"],
    #   "副作用": {}
    # }
    def test_distraction_budget_impact(self) -> None:
        config = KadokaConfig(seed=9, distraction_rate=1.0, max_budget_impact=1, exploration_budget=12)
        entries = play_game(config, 4)["player"].trace
        for entry in entries:
            self.assertEqual(entry["candidate_limit_before"], 12)
            self.assertEqual(entry["candidate_limit_after"], 11)

    # {
    #   "責務": {"test_distraction_stays_out_of_memory": "無駄な推論が記憶に入らないことを確かめる"},
    #   "処理": ["発生率 1 で受理を続けて記憶の見立てを集める", "見立ての成功数の合計が受理数と一致し、無駄な推論の名が無いことを確かめる"],
    #   "副作用": {}
    # }
    def test_distraction_stays_out_of_memory(self) -> None:
        config = KadokaConfig(seed=9, distraction_rate=1.0)
        player = KadokaPlayer(config)
        player.new_game("g")
        board = kadoka_benchmark.starting_board()
        accepted = 0
        for turn in range(6):
            player.begin_turn({"board": board}, turn)
            self.assertIsNotNone(player.propose())
            player.report(True)
            accepted += 1
        snapshot = player.memory.snapshot()
        self.assertEqual(sum(v["success"] for v in snapshot.values()), accepted)
        for key in snapshot:
            self.assertFalse(key.startswith("mikan"))
            self.assertNotIn(key.split(":")[0], DISTRACTION_EVENTS)

    # {
    #   "責務": {"test_config_validation": "設定値の不正を拒否することを確かめる"},
    #   "処理": ["bool の seed・範囲外の率・0 の retry を入れて例外を確かめる"],
    #   "副作用": {}
    # }
    def test_config_validation(self) -> None:
        with self.assertRaises(KadokaError):
            KadokaConfig(seed=True)
        with self.assertRaises(KadokaError):
            KadokaConfig(seed=1, distraction_rate=1.5)
        with self.assertRaises(KadokaError):
            KadokaConfig(seed=1, retry_limit=0)


class PresentationAndTelemetryTest(unittest.TestCase):
    # {
    #   "責務": {"test_presentation_does_not_change_decisions": "表示の ON/OFF で着手列が変わらないことを確かめる"},
    #   "処理": ["表示 ON と OFF の設定で同じ対局を回し、提案列を比べる", "台詞の変換を確かめる"],
    #   "副作用": {}
    # }
    def test_presentation_does_not_change_decisions(self) -> None:
        on = play_game(KadokaConfig(seed=21, presentation_enabled=True), 8)["proposals"]
        off = play_game(KadokaConfig(seed=21, presentation_enabled=False), 8)["proposals"]
        self.assertEqual(on, off)
        self.assertEqual(KadokaPresenter(True).public_line("selected_here"), "ここ")
        self.assertEqual(KadokaPresenter(True).public_line("win"), "かった うれしい")
        self.assertEqual(KadokaPresenter(True).public_line("lose"), "まけた")
        self.assertIsNone(KadokaPresenter(False).public_line("selected_here"))
        self.assertFalse(KadokaPresenter(False).image_visible())
        self.assertTrue(KadokaPresenter(True).image_visible())

    # {
    #   "責務": {"test_thought_lines": "reason code が脳内の文字列へ変わり、表示 OFF では空になることを確かめる"},
    #   "処理": ["reason 付きの trace 1 件を変換する"],
    #   "副作用": {}
    # }
    def test_thought_lines(self) -> None:
        entry = {"reasons": ["can_capture", "selected_here"]}
        self.assertEqual(KadokaPresenter(True).thought_lines(entry), ["取れる", "....ここ"])
        self.assertEqual(KadokaPresenter(False).thought_lines(entry), [])

    # {
    #   "責務": {"test_split_telemetry_separates_rejected": "受理手と拒否記録が分かれ、棋譜へ拒否が混入しないことを確かめる"},
    #   "処理": ["拒否を含む対局を回す", "legal に outcome が無く、rejected が全て illegal であることを確かめる"],
    #   "副作用": {}
    # }
    def test_split_telemetry_separates_rejected(self) -> None:
        player = play_game(KadokaConfig(seed=31, distraction_enabled=False), 6)["player"]
        split = split_telemetry(player.trace)
        accepted = [e for e in player.trace if e["outcome"] == "accepted"]
        illegal = [e for e in player.trace if e["outcome"] == "illegal"]
        self.assertTrue(illegal)
        self.assertEqual(len(split["legal"]), len(accepted))
        self.assertTrue(all(set(r) == {"game_id", "turn", "from", "to"} for r in split["legal"]))
        self.assertTrue(all(r["outcome"] == "illegal" for r in split["rejected"]))
        self.assertEqual(len(split["rejected"]), len(illegal))

    # {
    #   "責務": {"test_provenance_keeps_version_seed_config": "出所の記録に版・seed・設定が入ることを確かめる"},
    #   "処理": ["設定から出所を作り、項目を確かめる"],
    #   "副作用": {}
    # }
    def test_provenance_keeps_version_seed_config(self) -> None:
        provenance = build_provenance(KadokaConfig(seed=77, distraction_rate=0.25))
        self.assertEqual(provenance["kadoka_version"], kadoka_core.KADOKA_VERSION)
        self.assertEqual(provenance["seed"], 77)
        self.assertEqual(provenance["config"]["distraction_rate"], 0.25)

    # {
    #   "責務": {"test_end_game_rejects_unknown_result": "未知の結果を拒否することを確かめる"},
    #   "処理": ["draw を入れて例外を確かめる"],
    #   "副作用": {}
    # }
    def test_end_game_rejects_unknown_result(self) -> None:
        player = KadokaPlayer(KadokaConfig(seed=1))
        player.new_game("g")
        with self.assertRaises(KadokaError):
            player.end_game("draw")


class BenchmarkTest(unittest.TestCase):
    # {
    #   "責務": {"test_benchmark_is_reproducible": "同じ seed と件数なら件数と digest が同じになることを確かめる"},
    #   "処理": ["同じ条件で 2 回測る", "時間以外の項目が同じか確かめる"],
    #   "副作用": {}
    # }
    def test_benchmark_is_reproducible(self) -> None:
        first = kadoka_benchmark.run_lightweight_benchmark(30, seed=3)
        second = kadoka_benchmark.run_lightweight_benchmark(30, seed=3)
        for key in ("proposals", "illegal_reports", "none_results", "proposal_digest"):
            self.assertEqual(first[key], second[key])
        self.assertEqual(first["decisions"], 30)

    # {
    #   "責務": {"test_benchmark_cli": "CLI が JSON を出し、不正な件数で 2 を返すことを確かめる"},
    #   "処理": ["正しい件数で main を呼び、JSON の項目を確かめる", "0 件で終了コード 2 を確かめる"],
    #   "副作用": {}
    # }
    def test_benchmark_cli(self) -> None:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = kadoka_benchmark.main(["--decisions", "5", "--seed", "2"])
        self.assertEqual(code, 0)
        self.assertIn("proposal_digest", out.getvalue())
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            self.assertEqual(kadoka_benchmark.main(["--decisions", "0"]), 2)


# {
#   "責務": {"ShogiExtensionTest": "持ち駒の打ち・成り・SFEN 変換・Core 接続点・baseline・棋譜の書き出しを確かめる"},
#   "処理": ["SFEN の解釈と後手番の回転を確かめる", "打ちと成りの候補を確かめる", "拒否後の刺し直しと未接続の接続点を確かめる", "baseline と games.jsonl の形を確かめる"],
#   "副作用": {}
# }
class ShogiExtensionTest(unittest.TestCase):
    # {
    #   "責務": {"fake_oracle": "テスト用の判定器。手数を SFEN の末尾に持ち、指定した手だけ受理する"},
    #   "処理": ["合法手を固定の 3 手にする", "受理は拒否候補を除く全て（再提出の確認用に最初の 1 手だけ拒否する）", "終局は 4 手で draw にする"],
    #   "補足": "規則の代用であり、本物の Core の判定ではない（テストだけに使う）"
    # }
    class FakeOracle:
        LEGAL = ["7g7f", "2g2f", "9g9f"]

        def __init__(self, reject_first: bool = False) -> None:
            self.reject_first = reject_first
            self.judged: list[str] = []

        def legal_moves(self, sfen: str) -> list[str]:
            return list(self.LEGAL)

        def judge(self, sfen: str, usi: str) -> bool:
            self.judged.append(usi)
            if self.reject_first and len(self.judged) == 1:
                return False
            return True

        def next_sfen(self, sfen: str, usi: str) -> str:
            plies = int(sfen.split()[3]) if len(sfen.split()) > 3 else 0
            return " ".join(sfen.split()[:3]) + f" {plies + 1}"

        def outcome(self, sfen: str) -> str | None:
            return "draw" if int(sfen.split()[3]) >= 4 else None

    START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 0"

    # {
    #   "責務": {"test_sfen_start_position": "初期局面を、盤の駒数と側の対応で読めることを確かめる"},
    #   "処理": ["初期局面を読む", "先手の玉が自分の側、後手の玉が相手側になることを確かめる"],
    #   "副作用": {}
    # }
    def test_sfen_start_position(self) -> None:
        from kadoka_sfen import parse_sfen

        parsed = parse_sfen(self.START)
        self.assertEqual(parsed["side"], "b")
        self.assertEqual(parsed["board"]["5i"], {"side": "self", "kind": "king"})
        self.assertEqual(parsed["board"]["5a"], {"side": "enemy", "kind": "king"})
        self.assertEqual(len(parsed["board"]), 40)

    # {
    #   "責務": {"test_sfen_white_is_rotated": "後手番は盤を回し、自分の玉が 1 段目側の向きで見えることを確かめる"},
    #   "処理": ["後手番の初期局面を読む", "自分の玉の位置が 5i に回ることを確かめる", "USI への戻しで元の座標（5a→5b）に戻ることを確かめる"],
    #   "副作用": {}
    # }
    def test_sfen_white_is_rotated(self) -> None:
        from kadoka_sfen import candidate_to_usi, parse_sfen

        parsed = parse_sfen(self.START.replace(" b ", " w "))
        self.assertEqual(parsed["board"]["5i"], {"side": "self", "kind": "king"})
        candidate = {"from": "5i", "to": "5h", "drop": False, "promote": False}
        self.assertEqual(candidate_to_usi(candidate, "w"), "5a5b")

    # {
    #   "責務": {"test_hand_and_drop_candidates": "持ち駒の枚数を読み、空きマスへの打ちを候補にすることを確かめる"},
    #   "処理": ["持ち駒 P を 1 枚持つ局面を読む", "打ちの候補が空きマスの数だけ出ることを確かめる", "打ちは P*マスの記号で、取れるとは見えない"],
    #   "副作用": {}
    # }
    def test_hand_and_drop_candidates(self) -> None:
        from kadoka_sfen import parse_sfen

        parsed = parse_sfen("4k4/9/9/9/9/9/9/9/4K4 b P 1")
        self.assertEqual(parsed["hand"], {"self": {"pawn": 1}, "enemy": {}})
        perceived = perceive_candidates(parsed["board"], parsed["hand"])
        drops = [c for c in perceived["candidates"] if c["drop"]]
        self.assertEqual(len(drops), 79)
        self.assertIn("P*5e", {c["key"] for c in drops})
        self.assertFalse(any(c["capture"] for c in drops))

    # {
    #   "責務": {"test_promotion_candidates": "敵陣へ入る移動に成る候補が付き、成った駒は成れないことを確かめる"},
    #   "処理": ["飛車が 3 段目へ入る移動を見る", "成る候補（+）と成らない候補の両方があることを確かめる", "成った飛車は斜めの一歩を持つことを確かめる"],
    #   "副作用": {}
    # }
    def test_promotion_candidates(self) -> None:
        from kadoka_core import _steps

        board = {"5i": {"side": "self", "kind": "rook"}, "1a": {"side": "enemy", "kind": "king"}}
        keys = {c["key"] for c in perceive_candidates(board)["candidates"]}
        self.assertIn("5i5c", keys)
        self.assertIn("5i5c+", keys)
        self.assertNotIn("5i5h+", keys)
        promoted_board = {"5e": {"side": "self", "kind": "rook", "promoted": True}}
        promoted_steps = _steps("rook", True)
        self.assertIn((1, 1, 1), promoted_steps)
        promoted_keys = {c["key"] for c in perceive_candidates(promoted_board)["candidates"]}
        self.assertFalse(any(key.endswith("+") for key in promoted_keys))

    # {
    #   "責務": {"test_play_turn_resubmits_after_rejection": "拒否された候補は同じ手番で再提出されず、受理された手が返ることを確かめる"},
    #   "処理": ["最初の 1 手を拒否する判定器で 1 手番を指す", "拒否された手と受理された手が違うことを確かめる", "局面が変わらないことを確かめる"],
    #   "副作用": {}
    # }
    def test_play_turn_resubmits_after_rejection(self) -> None:
        from kadoka_league import play_turn

        player = KadokaPlayer(KadokaConfig(seed=3))
        player.new_game("g-turn")
        oracle = self.FakeOracle(reject_first=True)
        result = play_turn(player, self.START, 0, oracle)
        self.assertIsNotNone(result["usi"])
        self.assertEqual(len(oracle.judged), 2)
        self.assertNotEqual(oracle.judged[0], oracle.judged[1])
        self.assertEqual(result["attempts"], 2)

    # {
    #   "責務": {"test_unconnected_core_is_explicit": "Core 未接続の接続点は、判定を求めると明示的に失敗することを確かめる"},
    #   "処理": ["未接続の判定器で 1 手番を指す", "KadokaError が出ることを確かめる"],
    #   "副作用": {}
    # }
    def test_unconnected_core_is_explicit(self) -> None:
        from kadoka_league import UnconnectedCore, play_turn

        player = KadokaPlayer(KadokaConfig(seed=1))
        player.new_game("g-none")
        with self.assertRaises(KadokaError):
            play_turn(player, self.START, 0, UnconnectedCore())

    # {
    #   "責務": {"test_play_game_and_jsonl_rows": "1 局を終局まで進め、games.jsonl の行が usi_match と同じ形で書けることを確かめる"},
    #   "処理": ["偽の判定器で Kadoka と Random を指させる", "手数が plies と一致することを確かめる", "書き出した行を export_games の判定に通す"],
    #   "副作用": {"一時ファイル": "テスト用の一時ディレクトリに games.jsonl を作る"}
    # }
    def test_play_game_and_jsonl_rows(self) -> None:
        import tempfile

        import importlib.util

        from kadoka_league import RandomOpponent, play_game, write_games_jsonl

        export_path = REPO_ROOT / "tools" / "league_dataset" / "export_games.py"
        spec = importlib.util.spec_from_file_location("export_games", export_path)
        export_games = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(export_games)

        player = KadokaPlayer(KadokaConfig(seed=5))
        played = play_game(player, RandomOpponent(5), self.FakeOracle(), self.START, True, "g-play", 10)
        game = played["game"]
        self.assertEqual(game["plies"], len(game["moves"]))
        self.assertEqual(game["result"], "draw")
        self.assertEqual(game["kadoka_result"], "draw")
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "games.jsonl"
            self.assertEqual(write_games_jsonl([game], path), 1)
            row = json.loads(path.read_text(encoding="utf-8").splitlines()[0])
        self.assertTrue(export_games.is_exportable(row))

    # {
    #   "責務": {"test_run_baseline_counts_both_opponents": "Random と仮の Maru（#203）の両方を、先後を入れ替えて同じ局数で指すことを確かめる"},
    #   "処理": ["偽の判定器で baseline を回す", "相手ごとの対局数が games と一致することを確かめる", "版の記録が入っていることを確かめる"],
    #   "副作用": {}
    # }
    def test_run_baseline_counts_both_opponents(self) -> None:
        from kadoka_league import run_baseline

        summary = run_baseline(KadokaConfig(seed=7), self.FakeOracle(), self.START, games=2, max_plies=10, include_standin=True)
        self.assertTrue({"random", "maru_standin"} <= set(summary["summary"]))
        for stats in summary["summary"].values():
            self.assertEqual(stats["games"], 2)
            self.assertEqual(stats["win"] + stats["lose"] + stats["draw"], 2)
        self.assertIn("maru_standin", summary["opponent_versions"])


if __name__ == "__main__":
    unittest.main()
