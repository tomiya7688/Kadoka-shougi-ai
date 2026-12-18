"""おばけ まる（tools/obake_maru）の候補生成・局所評価・予算・再試行・発話を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/obake_maru を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "obake_maru"))

import maru_brain  # noqa: E402
import maru_model  # noqa: E402
import maru_presentation  # noqa: E402
from maru_decision import MaruRetryState, decide  # noqa: E402
from maru_model import MaruConfig, MaruPosition, Move, move_key  # noqa: E402
from maru_presentation import MaruPresentation  # noqa: E402

# 正しい移動規則（検査用の判定 = Core の代わり）。桂馬は正しく斜め前へ跳ぶ。
TRUE_STEPS = {
    "P": [(0, 1)],
    "L": [],
    "N": [(-1, 2), (1, 2)],
    "S": [(-1, 1), (0, 1), (1, 1), (-1, -1), (1, -1)],
    "G": [(-1, 1), (0, 1), (1, 1), (-1, 0), (1, 0), (0, -1)],
    "B": [],
    "R": [],
    "K": [(-1, 1), (0, 1), (1, 1), (-1, 0), (1, 0), (-1, -1), (0, -1), (1, -1)],
}
TRUE_SLIDES = {
    "L": [(0, 1)],
    "B": [(1, 1), (-1, 1), (1, -1), (-1, -1)],
    "R": [(0, 1), (0, -1), (1, 0), (-1, 0)],
}


# {
#   "責務": {"make_position": "テスト用の局面を作る"},
#   "処理": ["盤の辞書と持ち駒を組み、持ち駒の欠けた側を空の辞書で補う"],
#   "引数": {
#     "cells": "(筋, 段) から (駒種, 側) への辞書",
#     "hands": "側から持ち駒の辞書への辞書。None なら両側とも空",
#     "side": "手番の側",
#     "terminal": "終局かどうか"
#   },
#   "戻り値": {"position": "作った局面"}
# }
def make_position(
    cells: dict, hands: dict | None = None, side: str = "black", terminal: bool = False
) -> MaruPosition:
    hands = hands or {}
    full = {"black": dict(hands.get("black", {})), "white": dict(hands.get("white", {}))}
    return MaruPosition(dict(cells), full, side, terminal)


# {
#   "責務": {"true_judge": "正しい移動規則で手の合法性を判定する（Core の代わりの検査用判定）"},
#   "処理": [
#     "打ちなら持ち駒があり、移動先が空いているかを見る（打ち歩の制限は見ない）",
#     "移動なら移動元が手番の駒か、移動先が自駒でないかを見る",
#     "一歩の移動は規則の表と照合し、滑りは途中のマスが空いているかを見る"
#   ],
#   "引数": {"position": "判定する局面", "move": "判定する手"},
#   "戻り値": {"legal": "正しい規則で指せるなら True"},
#   "副作用": {}
# }
def true_judge(position: MaruPosition, move: Move) -> bool:
    side = position.side_to_move
    if move.source is None:
        return position.hands[side].get(move.drop, 0) > 0 and move.target not in position.cells
    if move.source not in position.cells:
        return False
    piece, owner = position.cells[move.source]
    if owner != side:
        return False
    occupant = position.cells.get(move.target)
    if occupant is not None and occupant[1] == side:
        return False
    dx = move.target[0] - move.source[0]
    dy = (move.target[1] - move.source[1]) * maru_model.forward_sign(side)
    if (dx, dy) in TRUE_STEPS.get(piece, []):
        return True
    for ddx, ddy in TRUE_SLIDES.get(piece, []):
        # 同じ向きに k マス進んだ位置か、途中が空いているかを見る。
        k = dx // ddx if ddx != 0 else (dy // ddy if ddy != 0 else 0)
        if k < 1 or (dx, dy) != (k * ddx, k * ddy):
            continue
        clear = all(
            (move.source[0] + ddx * i, move.source[1] + ddy * i * maru_model.forward_sign(side))
            not in position.cells
            for i in range(1, k)
        )
        if clear:
            return True
    return False


# {
#   "責務": {"accept_all": "どの手も合法とする判定（予算・順序の検査用）"},
#   "処理": ["常に True を返す"],
#   "引数": {"position": "局面", "move": "手"},
#   "戻り値": {"legal": "常に True"}
# }
def accept_all(position: MaruPosition, move: Move) -> bool:
    return True


# {
#   "責務": {"zero_noise": "揺らぎを 0 にした既定設定を作る（順序の検査用）"},
#   "処理": ["振れ幅 0 の MaruConfig を返す"],
#   "戻り値": {"config": "揺らぎが 0 の設定"}
# }
def zero_noise(**changes) -> MaruConfig:
    base = {"noise_amplitude_milli": 0}
    base.update(changes)
    return MaruConfig(**base)


# {
#   "責務": {"busy_position": "候補が多い検査用の局面を作る（予算の検査用）"},
#   "処理": ["先手の玉、金、歩、飛、持ち駒の歩を置く", "後手の玉と歩を置く"],
#   "戻り値": {"position": "検査用の局面"}
# }
def busy_position() -> MaruPosition:
    cells = {
        (5, 9): ("K", "black"),
        (4, 9): ("G", "black"),
        (1, 7): ("P", "black"),
        (2, 7): ("P", "black"),
        (3, 7): ("P", "black"),
        (4, 7): ("P", "black"),
        (5, 7): ("P", "black"),
        (8, 8): ("R", "black"),
        (5, 1): ("K", "white"),
        (5, 3): ("P", "white"),
    }
    return make_position(cells, {"black": {"P": 2}}, "black")


class CandidateTest(unittest.TestCase):
    def test_candidates_are_deterministic(self) -> None:
        pos = busy_position()
        first = [move_key(m) for m in maru_model.generate_candidates(pos)]
        second = [move_key(m) for m in maru_model.generate_candidates(pos)]
        self.assertEqual(first, second)
        self.assertTrue(first)

    def test_maru_proposes_intentional_illegal_knight_jump(self) -> None:
        # まるは桂馬を真っすぐ2マス跳ぶと信じているため、その手を候補にする（Issue #203 の意図的な違法手）。
        pos = make_position({(5, 9): ("N", "black")})
        keys = [move_key(m) for m in maru_model.generate_candidates(pos)]
        self.assertEqual(keys, ["59-57"])
        self.assertFalse(true_judge(pos, maru_model.generate_candidates(pos)[0]))

    def test_empty_position_has_no_candidates(self) -> None:
        self.assertEqual(maru_model.generate_candidates(make_position({})), [])


class BrainTest(unittest.TestCase):
    def test_features_sum_to_total_and_all_present(self) -> None:
        pos = busy_position()
        move = maru_model.generate_candidates(pos)[0]
        trace = maru_brain.score_candidate(pos, move, "s", MaruConfig())
        self.assertEqual(set(trace["features"]), set(maru_brain.FEATURE_ORDER))
        self.assertAlmostEqual(trace["total"], sum(trace["features"].values()))

    def test_capture_wins_without_piece_value_table(self) -> None:
        # 飛車で歩を取る手が、盤上の他の手より高く評価される（駒種の価値差は付けない）。
        pos = make_position(
            {(5, 5): ("R", "black"), (5, 2): ("P", "white"), (5, 9): ("K", "black")}
        )
        cfg = zero_noise()
        capture = maru_brain.score_candidate(pos, Move((5, 5), (5, 2), None, False), "s", cfg)
        self.assertEqual(capture["features"]["capture_bonus"], cfg.capture_bonus)
        outcome = decide(pos, "s", accept_all, cfg)
        # 敵陣に入る取る手は、成りの候補が取る手として最上位になる（成りの加点が足される）。
        self.assertEqual(outcome["move"], "55-52+")

    def test_captured_piece_kind_does_not_change_capture_bonus(self) -> None:
        cfg = zero_noise()
        rook_pos = make_position({(5, 5): ("B", "black"), (4, 4): ("R", "white")})
        pawn_pos = make_position({(5, 5): ("B", "black"), (4, 4): ("P", "white")})
        move = Move((5, 5), (4, 4), None, False)
        a = maru_brain.score_candidate(rook_pos, move, "s", cfg)
        b = maru_brain.score_candidate(pawn_pos, move, "s", cfg)
        self.assertEqual(a["features"]["capture_bonus"], b["features"]["capture_bonus"])

    def test_abundance_reason_for_many_pawns(self) -> None:
        pos = make_position(
            {(1, 7): ("P", "black"), (2, 7): ("P", "black"), (3, 7): ("P", "black")}
        )
        cfg = zero_noise()
        trace = maru_brain.score_candidate(pos, Move((1, 7), (1, 6), None, False), "s", cfg)
        self.assertAlmostEqual(trace["features"]["abundance_bias"], 3 * cfg.abundance_per_piece)
        self.assertEqual(trace["reason"], "abundance.P")

    def test_scarcity_for_single_piece(self) -> None:
        pos = make_position({(5, 5): ("R", "black")})
        cfg = zero_noise()
        trace = maru_brain.score_candidate(pos, Move((5, 5), (5, 4), None, False), "s", cfg)
        self.assertEqual(trace["features"]["scarcity_bias"], cfg.scarcity_bonus)

    def test_noise_is_seed_dependent_and_reproducible(self) -> None:
        pos = busy_position()
        move = maru_model.generate_candidates(pos)[3]
        cfg = MaruConfig()
        self.assertEqual(
            maru_brain.noise_for("a", pos, move, cfg), maru_brain.noise_for("a", pos, move, cfg)
        )
        self.assertNotEqual(
            maru_brain.noise_for("a", pos, move, cfg), maru_brain.noise_for("b", pos, move, cfg)
        )


class DecisionTest(unittest.TestCase):
    def test_same_seed_gives_same_result(self) -> None:
        pos = busy_position()
        cfg = MaruConfig()
        a = decide(pos, "seed-1", accept_all, cfg)
        b = decide(pos, "seed-1", accept_all, cfg)
        self.assertEqual(a["move"], b["move"])
        self.assertEqual(a["traces"], b["traces"])
        self.assertEqual(a["fruit_events"], b["fruit_events"])

    def test_fruit_thought_consumes_budget_and_can_cut_scoring(self) -> None:
        pos = busy_position()
        # 果物の思考を必ず発火させ、予算 60 では 42 が果物に使われて候補評価が途中で止まる。
        fruit = decide(pos, "s", accept_all, MaruConfig(budget_steps=60, fruit_fire_permille=1000))
        self.assertEqual(
            [e["thought"] for e in fruit["fruit_events"]],
            ["fruit.apple", "fruit.pear", "fruit.compare"],
        )
        self.assertEqual(fruit["decision_status"], "partial")
        self.assertEqual(fruit["budget_remaining"], 0)
        self.assertEqual(len(fruit["traces"]), 18)
        # 果物を発火させない場合は、同じ予算で評価が多く進む。
        plain = decide(pos, "s", accept_all, MaruConfig(budget_steps=60, fruit_fire_permille=0))
        self.assertGreater(len(plain["traces"]), len(fruit["traces"]))

    def test_budget_too_small_for_any_score(self) -> None:
        pos = busy_position()
        out = decide(pos, "s", accept_all, MaruConfig(budget_steps=20, fruit_fire_permille=1000))
        self.assertEqual(out["stop_reason"], "budget_exhausted")
        self.assertIsNone(out["move"])

    def test_distraction_text_does_not_change_budget_or_moves(self) -> None:
        pos = busy_position()
        cfg = MaruConfig(budget_steps=60, fruit_fire_permille=1000)
        before = decide(pos, "s", accept_all, cfg)
        saved = dict(maru_presentation.UTTERANCES)
        try:
            maru_presentation.UTTERANCES.update(
                {"fruit.apple": "変えた文言", "fruit.compare": "別の文言"}
            )
            after = decide(pos, "s", accept_all, cfg)
        finally:
            maru_presentation.UTTERANCES.clear()
            maru_presentation.UTTERANCES.update(saved)
        self.assertEqual(before["budget_remaining"], after["budget_remaining"])
        self.assertEqual(before["move"], after["move"])
        self.assertEqual(before["fruit_events"], after["fruit_events"])

    def test_cancel_returns_cancelled(self) -> None:
        out = decide(busy_position(), "s", accept_all, MaruConfig(), cancel_check=lambda: True)
        self.assertEqual(out["stop_reason"], "cancelled")
        self.assertIsNone(out["move"])

    def test_no_candidate_and_terminal(self) -> None:
        self.assertEqual(decide(make_position({}), "s", accept_all)["stop_reason"], "no_candidate")
        self.assertEqual(decide(busy_position(), "s", accept_all)["stop_reason"], "accepted")
        terminal = make_position({(5, 5): ("R", "black")}, terminal=True)
        self.assertEqual(decide(terminal, "s", accept_all)["stop_reason"], "terminal")

    def test_side_flip_mirrors_the_proposal(self) -> None:
        # 先手の金の前進（55-44）を、後手では盤の中央から見て対称の手（55-46）として選ぶ。
        black = make_position({(5, 5): ("G", "black")}, side="black")
        white = make_position({(5, 5): ("G", "white")}, side="white")
        cfg = zero_noise()
        self.assertEqual(decide(black, "s", accept_all, cfg)["move"], "55-44")
        self.assertEqual(decide(white, "s", accept_all, cfg)["move"], "55-46")

    def test_retry_skips_rejected_and_keeps_position(self) -> None:
        pos = busy_position()
        before = pos.key()
        cfg = zero_noise(max_retries=5)
        calls: list[str] = []

        def reject_first_two(position: MaruPosition, move: Move) -> bool:
            calls.append(move_key(move))
            return len(calls) > 2

        state = MaruRetryState()
        out = decide(pos, "s", reject_first_two, cfg, retry_state=state)
        self.assertEqual(out["stop_reason"], "accepted")
        self.assertEqual(len(out["rejected_records"]), 2)
        self.assertEqual(set(state.rejected), set(calls[:2]))
        self.assertEqual(pos.key(), before)
        self.assertEqual(out["next_position"].side_to_move, "white")

    def test_rejected_candidate_is_not_repeated_in_same_cycle(self) -> None:
        pos = busy_position()
        cfg = zero_noise(max_retries=5)
        state = MaruRetryState()
        first = decide(pos, "s", lambda p, m: False, cfg, retry_state=state)
        self.assertEqual(first["stop_reason"], "retry_limit")
        second = decide(pos, "s", accept_all, cfg, retry_state=state)
        self.assertTrue(set(state.rejected).isdisjoint({second["move"]}))
        self.assertNotIn(second["move"], {p["move"] for p in first["proposals"]})

    def test_retry_limit_stops_and_leaves_position(self) -> None:
        pos = busy_position()
        out = decide(
            pos, "s", lambda p, m: False, MaruConfig(max_retries=2, noise_amplitude_milli=0)
        )
        self.assertEqual(out["stop_reason"], "retry_limit")
        self.assertEqual(len(out["proposals"]), 3)
        self.assertIsNone(out["move"])

    def test_only_illegal_candidate_gives_no_legal_proposal(self) -> None:
        pos = make_position({(5, 9): ("N", "black")})
        before = pos.key()
        out = decide(pos, "s", true_judge, MaruConfig())
        self.assertEqual(out["stop_reason"], "no_legal_proposal")
        self.assertEqual(out["rejected_records"][0]["category"], "illegal")
        self.assertFalse(out["rejected_records"][0]["accepted"])
        self.assertEqual(pos.key(), before)

    def test_provenance_is_recorded(self) -> None:
        out = decide(busy_position(), "seed-x", accept_all, MaruConfig())
        self.assertEqual(out["provenance"]["seed"], "seed-x")
        self.assertEqual(out["provenance"]["algorithm_version"], maru_model.ALGORITHM_VERSION)
        self.assertEqual(out["provenance"]["config_version"], maru_model.CONFIG_VERSION)

    def test_invalid_config_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            decide(busy_position(), "s", accept_all, MaruConfig(fruit_fire_permille=1001))


class PresentationTest(unittest.TestCase):
    def test_three_required_lines(self) -> None:
        p = MaruPresentation(True)
        self.assertEqual(p.utter_event("win"), "勝ったのだ！まるつよいのだ！")
        self.assertEqual(p.utter_event("loss"), "負けたのだ！しょんぼりなのだ...")
        self.assertEqual(p.utter_event("own_piece_captured"), "ひどいのだ！")

    def test_abundance_pawn_line(self) -> None:
        self.assertEqual(
            MaruPresentation(True).utter_reason("abundance.P"), "歩はたくさんいるのだ！"
        )

    def test_disabled_presentation_is_silent(self) -> None:
        p = MaruPresentation(False)
        self.assertIsNone(p.utter_event("win"))
        self.assertIsNone(p.utter_reason("capture"))

    def test_unknown_reason_uses_fallback(self) -> None:
        self.assertEqual(
            MaruPresentation(True).utter_reason("no.such"), maru_presentation.FALLBACK_UTTERANCE
        )


if __name__ == "__main__":
    unittest.main()
