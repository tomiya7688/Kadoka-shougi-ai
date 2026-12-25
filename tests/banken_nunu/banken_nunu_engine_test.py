"""番犬ヌーヌーの Full Engine（着手選択）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import engine as eng  # noqa: E402


# {
#   "責務": {"_FixedSource": "決まった着手を返す、または None を返す着手元（検査用）"},
#   "フィールド": {"move": "返す着手", "calls": "呼ばれた回数"}
# }
class _FixedSource:
    # {
    #   "責務": {"__init__": "返す着手を受け取り、呼び出し回数を 0 で始める"},
    #   "引数": {"move": "返す着手（None 可）"}
    # }
    def __init__(self, move: str | None) -> None:
        self.move = move
        self.calls = 0

    # {
    #   "責務": {"select_move": "決まった着手を返す"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手"},
    #   "戻り値": {"move": "決まった着手"}
    # }
    def select_move(self, position_id: str, legal_moves):
        self.calls += 1
        return self.move


# {
#   "責務": {"BankenNunuEngineTest": "縄張りの状態ごとの着手元の選択と fallback 使用率を確かめる"},
#   "処理": ["ROUTE で定跡候補を使うことを確かめる", "IN で専門モデルを使うことを確かめる", "合法手外の候補は fallback へ回すことを確かめる", "OUT と MEDIUM の比較を確かめる", "失敗と使用率を確かめる"],
#   "補足": ["期待値は手計算で書く（縄張りは a-b-c / a-b-d、anchor は P3、既定のしきい値）"]
# }
class BankenNunuEngineTest(unittest.TestCase):
    # {
    #   "責務": {"_territory": "正規経路 2 本、anchor 1 つ、変化 1 本の縄張りを作る"},
    #   "戻り値": "OpeningTerritory"
    # }
    @staticmethod
    def _territory() -> bt.OpeningTerritory:
        return bt.OpeningTerritory(
            territory_id="t1",
            game_id="game_a",
            ruleset="rule_a",
            canonical_routes=(("a", "b", "c"), ("a", "b", "d")),
            anchor_positions=("P3",),
            allowed_variations=(("a", "x"),),
            max_opening_ply=4,
        )

    # {
    #   "責務": {"test_route_uses_opening": "正規経路の上では定跡ポリシーの候補を使う"},
    #   "処理": ["ROUTE の観測を作る", "定跡候補を合法手に入れる", "source が opening になることを確かめる"]
    # }
    def test_route_uses_opening(self) -> None:
        opening = _FixedSource("c")
        engine = eng.BankenNunuEngine(self._territory(), _FixedSource("d"), _FixedSource("q"), opening)
        obs = bt.Observation("P1", ("a",), anchor_distance=3, coverage_visits=0)
        choice = engine.choose(obs, ["c", "d", "q"])
        self.assertEqual(choice.source, "opening")
        self.assertEqual(choice.move, "c")
        self.assertEqual(choice.state, bt.TerritoryState.ROUTE)
        self.assertEqual(engine.fallback_used, 0)

    # {
    #   "責務": {"test_in_territory_uses_specialist": "anchor に到達した正規経路では専門モデルを使う"},
    #   "処理": ["anchor の観測を作る", "専門モデルの候補を使うことを確かめる", "比較は無いことを確かめる"]
    # }
    def test_in_territory_uses_specialist(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), _FixedSource("d"), _FixedSource("q"))
        obs = bt.Observation("P3", ("a", "b", "c"), anchor_distance=0, coverage_visits=0)
        choice = engine.choose(obs, ["d", "q"])
        self.assertEqual(choice.state, bt.TerritoryState.IN_TERRITORY)
        self.assertEqual((choice.source, choice.move, choice.compared), ("specialist", "d", False))

    # {
    #   "責務": {"test_illegal_specialist_move_falls_back": "専門モデルの着手が合法手に無い時は fallback を使い、使用を数える"},
    #   "処理": ["専門モデルが合法手外の着手を返す観測を作る", "fallback の着手が選ばれることを確かめる", "使用率が 1 になることを確かめる"]
    # }
    def test_illegal_specialist_move_falls_back(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), _FixedSource("zz"), _FixedSource("q"))
        obs = bt.Observation("P3", ("a", "b", "c"), anchor_distance=0, coverage_visits=0)
        choice = engine.choose(obs, ["d", "q"])
        self.assertEqual((choice.source, choice.move), ("fallback", "q"))
        self.assertEqual(engine.fallback_used, 1)
        self.assertEqual(engine.total_moves, 1)
        self.assertEqual(engine.fallback_rate, 1.0)

    # {
    #   "責務": {"test_out_of_territory_uses_fallback": "縄張りの外では fallback を使う"},
    #   "処理": ["逸脱して信頼度が低い観測を作る", "OUT で fallback が選ばれることを確かめる", "専門モデルを呼ばないことを確かめる"]
    # }
    def test_out_of_territory_uses_fallback(self) -> None:
        specialist = _FixedSource("d")
        engine = eng.BankenNunuEngine(self._territory(), specialist, _FixedSource("q"))
        obs = bt.Observation("P9", ("a", "z"), anchor_distance=4, coverage_visits=0)
        choice = engine.choose(obs, ["d", "q"])
        self.assertEqual(choice.state, bt.TerritoryState.OUT_OF_TERRITORY)
        self.assertEqual((choice.source, choice.move), ("fallback", "q"))
        self.assertEqual(specialist.calls, 0)

    # {
    #   "責務": {"test_medium_compares_and_prefers_specialist": "MEDIUM では両方の候補を記録し、既定で専門モデルを選ぶ"},
    #   "処理": ["逸脱して信頼度が中程度の観測を作る（距離 2、visit 10 で score 0.5）", "比較フラグと両候補を確かめる", "専門モデルの着手が選ばれることを確かめる"]
    # }
    def test_medium_compares_and_prefers_specialist(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), _FixedSource("d"), _FixedSource("q"))
        obs = bt.Observation("P9", ("a", "z"), anchor_distance=2, coverage_visits=10)
        choice = engine.choose(obs, ["d", "q"])
        self.assertTrue(choice.compared)
        self.assertEqual((choice.specialist_candidate, choice.fallback_candidate), ("d", "q"))
        self.assertEqual((choice.source, choice.move), ("specialist", "d"))

    # {
    #   "責務": {"test_no_candidate_raises": "どの着手元も合法手を返せない時は失敗にする"},
    #   "処理": ["OUT の観測で fallback が None を返す", "RuntimeError になることを確かめる"]
    # }
    def test_no_candidate_raises(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), None, _FixedSource(None))
        obs = bt.Observation("P9", ("a", "z"), anchor_distance=4, coverage_visits=0)
        with self.assertRaises(RuntimeError):
            engine.choose(obs, ["d", "q"])

    # {
    #   "責務": {"test_empty_legal_moves_raises": "合法手が空の時は ValueError にする"},
    #   "処理": ["合法手を空で渡す", "ValueError になることを確かめる"]
    # }
    def test_empty_legal_moves_raises(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), _FixedSource("d"), _FixedSource("q"))
        obs = bt.Observation("P3", ("a", "b", "c"), anchor_distance=0, coverage_visits=0)
        with self.assertRaises(ValueError):
            engine.choose(obs, [])

    # {
    #   "責務": {"test_fallback_rate_is_zero_before_moves": "手を選ぶ前の fallback 使用率は 0 である"},
    #   "処理": ["新しいエンジンを作る", "使用率が 0.0 になることを確かめる"]
    # }
    def test_fallback_rate_is_zero_before_moves(self) -> None:
        engine = eng.BankenNunuEngine(self._territory(), None, None)
        self.assertEqual(engine.fallback_rate, 0.0)


if __name__ == "__main__":
    unittest.main()
