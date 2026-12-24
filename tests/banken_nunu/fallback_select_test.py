"""番犬ヌーヌーの着手選択と fallback 境界、逸脱の分類の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import deviation as dv  # noqa: E402
import fallback_select as fs  # noqa: E402
from banken_nunu_territory import FamiliarityLevel as FL  # noqa: E402
from banken_nunu_territory import TerritoryState as TS  # noqa: E402

LEGAL = ["a", "b", "c"]


# 決定的な供給源の検査用の実装。固定の候補を返し、呼ばれた回数を数える。
# {
#   "責務": {"FixedSource": "固定の候補を返す MoveSource の検査用の実装"},
#   "フィールド": {"move": "返す候補（None 可）", "calls": "呼ばれた回数"},
#   "補足": ["実際の専門モデルや fallback の代用にだけ使う"]
# }
class FixedSource:
    def __init__(self, move: str | None) -> None:
        self.move = move
        self.calls = 0

    # {
    #   "責務": {"select_move": "固定の候補を返し、呼ばれた回数を増やす"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "固定の候補（None 可）"}
    # }
    def select_move(self, position_id: str, legal_moves):
        self.calls += 1
        return self.move


# 着手選択と逸脱分類の検査。期待値は手で決めた値を使う。
# {
#   "責務": {"SelectionTest": "状態ごとの着手選択、fallback 境界、逸脱の分類を確かめる"},
#   "処理": [
#     "ROUTE は定跡候補を優先する",
#     "IN と NEAR は専門モデルを使い、合法でなければ fallback を使う",
#     "MEDIUM では fallback 候補を記録する",
#     "OUT は fallback だけを使い、無ければ失敗にする",
#     "合法手が空の時と逸脱の経路が空の時は失敗にする",
#     "逸脱を canonical / counter / weird に分ける"
#   ],
#   "補足": ["将棋の名称を使わず、文字列の識別子で検査する（ゲーム非依存の確認）"]
# }
class SelectionTest(unittest.TestCase):
    # {
    #   "責務": {"test_route_prefers_opening": "ROUTE で定跡候補があれば専門モデルを呼ばずにそれを使う"}
    # }
    def test_route_prefers_opening(self) -> None:
        spec = FixedSource("b")
        result = fs.select_move(TS.ROUTE, FL.HIGH, "p", LEGAL, "a", spec, None)
        self.assertEqual(result.move, "a")
        self.assertEqual(result.source, "opening")
        self.assertFalse(result.used_fallback)
        self.assertEqual(spec.calls, 0)

    # {
    #   "責務": {"test_route_falls_back_to_specialist": "ROUTE で定跡候補が無ければ専門モデル、無ければ fallback を使う"}
    # }
    def test_route_falls_back_to_specialist(self) -> None:
        result = fs.select_move(TS.ROUTE, FL.HIGH, "p", LEGAL, None, FixedSource("c"), FixedSource("b"))
        self.assertEqual((result.move, result.source), ("c", "specialist"))
        result = fs.select_move(TS.ROUTE, FL.HIGH, "p", LEGAL, None, FixedSource(None), FixedSource("b"))
        self.assertEqual((result.move, result.source, result.used_fallback), ("b", "fallback", True))

    # {
    #   "責務": {"test_in_uses_specialist": "IN_TERRITORY で専門モデルが合法なら使い、fallback は呼ばない"}
    # }
    def test_in_uses_specialist(self) -> None:
        fb = FixedSource("a")
        result = fs.select_move(TS.IN_TERRITORY, FL.HIGH, "p", LEGAL, None, FixedSource("b"), fb)
        self.assertEqual((result.move, result.source, result.used_fallback), ("b", "specialist", False))
        self.assertEqual(fb.calls, 0)

    # {
    #   "責務": {"test_illegal_specialist_uses_fallback": "専門モデルが合法手にない候補を返したら fallback を使う"}
    # }
    def test_illegal_specialist_uses_fallback(self) -> None:
        result = fs.select_move(TS.IN_TERRITORY, FL.HIGH, "p", LEGAL, None, FixedSource("zz"), FixedSource("c"))
        self.assertEqual((result.move, result.source, result.used_fallback), ("c", "fallback", True))

    # {
    #   "責務": {"test_near_medium_records_fallback": "NEAR の MEDIUM では fallback 候補を記録し、既定では専門モデルを選ぶ"}
    # }
    def test_near_medium_records_fallback(self) -> None:
        result = fs.select_move(TS.NEAR_TERRITORY, FL.MEDIUM, "p", LEGAL, None, FixedSource("a"), FixedSource("c"))
        self.assertEqual((result.move, result.source), ("a", "specialist"))
        self.assertEqual(result.specialist_move, "a")
        self.assertEqual(result.fallback_move, "c")

    # {
    #   "責務": {"test_near_high_skips_comparison": "NEAR の HIGH では fallback 候補を記録しない"}
    # }
    def test_near_high_skips_comparison(self) -> None:
        fb = FixedSource("c")
        result = fs.select_move(TS.NEAR_TERRITORY, FL.HIGH, "p", LEGAL, None, FixedSource("a"), fb)
        self.assertIsNone(result.fallback_move)
        self.assertEqual(fb.calls, 0)

    # {
    #   "責務": {"test_out_uses_only_fallback": "OUT_OF_TERRITORY は専門モデルを呼ばず fallback だけを使う"}
    # }
    def test_out_uses_only_fallback(self) -> None:
        spec = FixedSource("a")
        result = fs.select_move(TS.OUT_OF_TERRITORY, FL.LOW, "p", LEGAL, None, spec, FixedSource("b"))
        self.assertEqual((result.move, result.source, result.used_fallback), ("b", "fallback", True))
        self.assertEqual(spec.calls, 0)

    # {
    #   "責務": {"test_failures": "fallback が無い OUT と、使える候補が無い IN、合法手が空の時に失敗にする"}
    # }
    def test_failures(self) -> None:
        with self.assertRaises(fs.FallbackUnavailableError):
            fs.select_move(TS.OUT_OF_TERRITORY, FL.LOW, "p", LEGAL, None, FixedSource("a"), None)
        with self.assertRaises(fs.FallbackUnavailableError):
            fs.select_move(TS.OUT_OF_TERRITORY, FL.LOW, "p", LEGAL, None, None, FixedSource("zz"))
        with self.assertRaises(fs.FallbackUnavailableError):
            fs.select_move(TS.IN_TERRITORY, FL.HIGH, "p", LEGAL, None, FixedSource(None), None)
        with self.assertRaises(ValueError):
            fs.select_move(TS.ROUTE, FL.HIGH, "p", [], "a", None, None)

    # {
    #   "責務": {"test_classify_deviation": "逸脱を許される変化の内外と咎めの有無で分ける"},
    #   "補足": ["許される変化の接頭辞は canonical、外で咎められた時は counter、咎められなければ weird"]
    # }
    def test_classify_deviation(self) -> None:
        variations = [["a", "b", "c"]]
        self.assertEqual(dv.classify_deviation(["a"], variations, False), dv.DeviationKind.CANONICAL)
        self.assertEqual(dv.classify_deviation(["a", "b", "c"], variations, True), dv.DeviationKind.CANONICAL)
        self.assertEqual(dv.classify_deviation(["a", "c"], variations, True), dv.DeviationKind.COUNTER)
        self.assertEqual(dv.classify_deviation(["c"], variations, False), dv.DeviationKind.WEIRD)
        # 許される変化より長い経路は接頭辞ではないので canonical にならない
        self.assertEqual(dv.classify_deviation(["a", "b", "c", "a"], variations, False), dv.DeviationKind.WEIRD)
        with self.assertRaises(ValueError):
            dv.classify_deviation([], variations, False)


if __name__ == "__main__":
    unittest.main()
