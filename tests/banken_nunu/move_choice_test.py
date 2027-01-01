"""番犬ヌーヌーの着手選択（move_choice）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import move_choice as mc  # noqa: E402


# {
#   "責務": {"FixedSource": "決めた手を返す出所を作り、尋ねられた回数を数える（検査用）"},
#   "フィールド": {"move": "返す手（None なら候補なし）", "calls": "尋ねられた回数"}
# }
class FixedSource:
    def __init__(self, move: str | None) -> None:
        self.move = move
        self.calls = 0

    # {
    #   "責務": {"select_move": "決めた手を返す"},
    #   "副作用": "尋ねられた回数を 1 増やす"
    # }
    def select_move(self, position_id: str, legal_moves):
        self.calls += 1
        return self.move


# {
#   "責務": {"MoveChoiceTest": "着手選択の規則（ROUTE・IN / NEAR・MEDIUM・OUT）と使用率を確かめる"},
#   "処理": ["各状態の出所の選択を確かめる", "合法手外の手を採らないことを確かめる", "失敗の条件を確かめる", "TerritoryTracker の判定と組み合わせて確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、文字列の着手で検査する"]
# }
class MoveChoiceTest(unittest.TestCase):
    LEGAL = ("a", "b", "x", "q")

    # {
    #   "責務": {"_territory": "正規経路 a-b-c、anchor P3、変化 a-x、上限 4 手の縄張りを作る"},
    #   "戻り値": "OpeningTerritory"
    # }
    @staticmethod
    def _territory() -> bt.OpeningTerritory:
        return bt.OpeningTerritory(
            territory_id="t1",
            game_id="game_a",
            ruleset="rule_a",
            canonical_routes=(("a", "b", "c"),),
            anchor_positions=("P3",),
            allowed_variations=(("a", "x"),),
            max_opening_ply=4,
        )

    # {
    #   "責務": {"_decision": "観測から判定を作る（ゲーム非依存の判定を使う）"},
    #   "引数": {"route": "着手の列", "distance": "anchor からの距離", "visits": "visit 回数"},
    #   "戻り値": "TerritoryDecision"
    # }
    def _decision(self, route: tuple[str, ...], distance: int, visits: int) -> bt.TerritoryDecision:
        obs = bt.Observation(position_id="P", route=route, anchor_distance=distance, coverage_visits=visits)
        return bt.classify(self._territory(), obs, bt.FamiliarityPolicy())

    # 正規経路上で anchor に届いていない判定（ROUTE）
    def _route(self) -> bt.TerritoryDecision:
        return self._decision(("a",), 2, 10)

    # 正規経路上で anchor に届いた判定（IN）
    def _in(self) -> bt.TerritoryDecision:
        obs = bt.Observation(position_id="P3", route=("a", "b", "c"), anchor_distance=0, coverage_visits=10)
        return bt.classify(self._territory(), obs, bt.FamiliarityPolicy())

    # 逸脱後で信頼度が高く anchor 未到達の判定（NEAR、比較なし）
    def _near_high(self) -> bt.TerritoryDecision:
        return self._decision(("a", "x", "q"), 0, 10)

    # 逸脱後で信頼度が中程度の判定（NEAR、比較あり）。距離 1、visit 10 で score 0.75
    def _medium(self) -> bt.TerritoryDecision:
        return self._decision(("a", "x", "q"), 1, 10)

    # 逸脱後で信頼度が低い判定（OUT）
    def _out(self) -> bt.TerritoryDecision:
        return self._decision(("a", "x", "q"), 4, 10)

    # 判定が期待どおりの状態・段階か確かめる（検査の前提）
    def test_fixture_states(self) -> None:
        self.assertIs(self._route().state, bt.TerritoryState.ROUTE)
        self.assertIs(self._in().state, bt.TerritoryState.IN_TERRITORY)
        self.assertIs(self._near_high().state, bt.TerritoryState.NEAR_TERRITORY)
        self.assertFalse(self._near_high().fallback_comparison)
        self.assertIs(self._medium().state, bt.TerritoryState.NEAR_TERRITORY)
        self.assertTrue(self._medium().fallback_comparison)
        self.assertIs(self._out().state, bt.TerritoryState.OUT_OF_TERRITORY)

    # ROUTE は定跡候補を先に使い、専門モデルを呼ばない
    def test_route_uses_opening_first(self) -> None:
        spec, fb, opening = FixedSource("b"), FixedSource("x"), FixedSource("a")
        choice = mc.choose_move(self._route(), "P", self.LEGAL, specialist=spec, fallback=fb, opening=opening)
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("a", mc.SOURCE_OPENING, False))
        self.assertEqual(spec.calls, 0)

    # ROUTE で定跡候補が無ければ専門モデルを使う
    def test_route_without_opening_uses_specialist(self) -> None:
        choice = mc.choose_move(self._route(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("x"), opening=FixedSource(None))
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("b", mc.SOURCE_SPECIALIST, False))

    # IN は専門モデルの手を使う
    def test_in_uses_specialist(self) -> None:
        fb = FixedSource("x")
        choice = mc.choose_move(self._in(), "P3", self.LEGAL, specialist=FixedSource("q"), fallback=fb)
        self.assertEqual((choice.move, choice.source), ("q", mc.SOURCE_SPECIALIST))
        self.assertEqual(fb.calls, 0)

    # NEAR（比較なし）で専門モデルが非合法手を返したら fallback を使い、fallback_used を立てる
    def test_near_illegal_specialist_falls_back(self) -> None:
        choice = mc.choose_move(self._near_high(), "P", self.LEGAL, specialist=FixedSource("zz"), fallback=FixedSource("x"))
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("x", mc.SOURCE_FALLBACK, True))

    # 専門モデルが None を返し fallback も無ければ失敗にする
    def test_no_move_available_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._near_high(), "P", self.LEGAL, specialist=FixedSource(None), fallback=None)

    # OUT は fallback の手を使い、専門モデルを呼ばない
    def test_out_uses_fallback(self) -> None:
        spec = FixedSource("b")
        choice = mc.choose_move(self._out(), "P", self.LEGAL, specialist=spec, fallback=FixedSource("q"))
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("q", mc.SOURCE_FALLBACK, True))
        self.assertEqual(spec.calls, 0)

    # OUT で fallback が無い時は既定の手で代用せず失敗にする
    def test_out_without_fallback_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._out(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=None)

    # OUT で fallback が非合法手を返したら失敗にする
    def test_out_illegal_fallback_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._out(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("zz"))

    # MEDIUM の既定は専門モデルを選び、両方の候補を記録する
    def test_medium_default_prefers_specialist(self) -> None:
        choice = mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("x"))
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("b", mc.SOURCE_SPECIALIST, False))
        self.assertEqual(choice.comparison, ("b", "x"))

    # MEDIUM で fallback を優先すると fallback の手を選ぶ
    def test_medium_prefers_fallback(self) -> None:
        choice = mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("x"), medium_prefers="fallback")
        self.assertEqual((choice.move, choice.source, choice.fallback_used), ("x", mc.SOURCE_FALLBACK, True))
        self.assertEqual(choice.comparison, ("b", "x"))

    # MEDIUM で優先側の候補が無ければもう一方を選ぶ
    def test_medium_falls_to_other_side(self) -> None:
        choice = mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource(None), fallback=FixedSource("x"))
        self.assertEqual((choice.move, choice.source), ("x", mc.SOURCE_FALLBACK))
        self.assertEqual(choice.comparison, (None, "x"))

    # MEDIUM で両方の候補が無い時は失敗にする
    def test_medium_both_missing_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource("zz"), fallback=FixedSource(None))

    # 合法手が空の局面では選ばない
    def test_empty_legal_moves_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._in(), "P3", (), specialist=FixedSource("a"))

    # 不正な medium_prefers は失敗にする
    def test_invalid_medium_prefers_raises(self) -> None:
        with self.assertRaises(mc.EngineError):
            mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource("b"), medium_prefers="opening")

    # 使用状況の件数と使用率を確かめる
    def test_stats_fallback_rate(self) -> None:
        stats = mc.MoveStats()
        self.assertEqual(stats.fallback_rate(), 0.0)
        spec = FixedSource("b")
        stats.record(mc.choose_move(self._in(), "P3", self.LEGAL, specialist=spec))
        stats.record(mc.choose_move(self._out(), "P", self.LEGAL, specialist=spec, fallback=FixedSource("q")))
        stats.record(mc.choose_move(self._medium(), "P", self.LEGAL, specialist=spec, fallback=FixedSource("x")))
        self.assertEqual((stats.total, stats.fallback_count, stats.comparison_count), (3, 1, 1))
        self.assertEqual(stats.fallback_rate(), 0.333333)

    # OUT で fallback を使った時の理由は OUT_OF_TERRITORY（#514）
    def test_reason_out_of_territory(self) -> None:
        choice = mc.choose_move(self._out(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("q"))
        self.assertEqual(choice.fallback_reason, mc.REASON_OUT_OF_TERRITORY)

    # IN で専門モデルが手を返せず fallback へ移った時の理由は SPECIALIST_NO_MOVE（#514）
    def test_reason_specialist_no_move(self) -> None:
        choice = mc.choose_move(self._in(), "P3", self.LEGAL, specialist=FixedSource(None), fallback=FixedSource("q"))
        self.assertEqual((choice.source, choice.fallback_reason), (mc.SOURCE_FALLBACK, mc.REASON_SPECIALIST_NO_MOVE))

    # MEDIUM で優先側（fallback）の手を選んだ時の理由（#514）
    def test_reason_medium_fallback_preferred(self) -> None:
        choice = mc.choose_move(
            self._medium(), "P", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("x"), medium_prefers="fallback"
        )
        self.assertEqual(choice.fallback_reason, mc.REASON_MEDIUM_FALLBACK_PREFERRED)

    # MEDIUM で優先側（専門モデル）が手を返さず fallback を選んだ時の理由（#514）
    def test_reason_medium_specialist_no_move(self) -> None:
        choice = mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource(None), fallback=FixedSource("x"))
        self.assertEqual(choice.fallback_reason, mc.REASON_MEDIUM_SPECIALIST_NO_MOVE)

    # 専門モデルの手を選んだ時は理由が無い（fallback を使っていない）
    def test_no_reason_when_specialist_used(self) -> None:
        choice = mc.choose_move(self._in(), "P3", self.LEGAL, specialist=FixedSource("b"), fallback=FixedSource("q"))
        self.assertIsNone(choice.fallback_reason)
        self.assertFalse(choice.fallback_used)

    # fallback_used と fallback_reason が食い違う、または未知の理由の時は作れない（#514）
    def test_inconsistent_reason_raises(self) -> None:
        decision = self._in()
        with self.assertRaises(ValueError):
            mc.MoveChoice("q", mc.SOURCE_FALLBACK, decision, True, None, None)
        with self.assertRaises(ValueError):
            mc.MoveChoice("b", mc.SOURCE_SPECIALIST, decision, False, None, mc.REASON_OUT_OF_TERRITORY)
        with self.assertRaises(ValueError):
            mc.MoveChoice("q", mc.SOURCE_FALLBACK, decision, True, None, "unknown")

    # 理由別の件数は fallback の時だけ増える（#514）
    def test_stats_reason_counts(self) -> None:
        stats = mc.MoveStats()
        spec = FixedSource("b")
        stats.record(mc.choose_move(self._in(), "P3", self.LEGAL, specialist=spec))
        stats.record(mc.choose_move(self._out(), "P", self.LEGAL, specialist=spec, fallback=FixedSource("q")))
        stats.record(mc.choose_move(self._out(), "P", self.LEGAL, specialist=spec, fallback=FixedSource("q")))
        stats.record(mc.choose_move(self._medium(), "P", self.LEGAL, specialist=FixedSource(None), fallback=FixedSource("x")))
        self.assertEqual(stats.reasons, {mc.REASON_OUT_OF_TERRITORY: 2, mc.REASON_MEDIUM_SPECIALIST_NO_MOVE: 1})
        self.assertEqual(sum(stats.reasons.values()), stats.fallback_count)


if __name__ == "__main__":
    unittest.main()
