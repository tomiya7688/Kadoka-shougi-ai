"""番犬ヌーヌーの対局の着手選択（full_chooser）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import io
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import full_chooser as fc  # noqa: E402
import legal_moves as lm  # noqa: E402
import usi_entry as ue  # noqa: E402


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
#   "責務": {"TableSource": "語の列から局面を引く合法手の出所を作る（USI 入口の検査用）"},
#   "フィールド": {"table": "語の列から LegalPosition への対応"}
# }
class TableSource:
    def __init__(self, table: dict[tuple[str, ...], lm.LegalPosition]) -> None:
        self.table = table

    # {
    #   "責務": {"query": "語の列に対応する局面を返す"},
    #   "エラー": {"LegalMoveError": "表に無い語の列"}
    # }
    def query(self, position_tokens):
        key = tuple(position_tokens)
        if key not in self.table:
            raise lm.LegalMoveError("表に無い局面です")
        return self.table[key]


# {
#   "責務": {"FullChooserTest": "縄張りの状態ごとの着手選択、MEDIUM の比較、集計、USI 入口との接続を確かめる"},
#   "処理": ["状態ごとに出所が選ばれることを確かめる", "選べない時に None を返すことを確かめる", "USI 入口と組み合わせて投了を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、文字列の着手で検査する"]
# }
class FullChooserTest(unittest.TestCase):
    POSITION = lm.LegalPosition(sfen="SFEN_P b - 1", moves=("a", "b", "x"))

    # {
    #   "責務": {"_decision": "状態と優先の値だけを持つ判定を作る（検査用の直接の値）"},
    #   "引数": {"state": "縄張りの状態", "comparison": "MEDIUM の比較を要求するか"},
    #   "戻り値": "TerritoryDecision"
    # }
    @staticmethod
    def _decision(state: bt.TerritoryState, comparison: bool = False) -> bt.TerritoryDecision:
        return bt.TerritoryDecision(
            state=state,
            match_kind=bt.MatchKind.NONE,
            familiarity_level=bt.FamiliarityLevel.MEDIUM,
            fallback_comparison=comparison,
            reason="検査用",
            on_route=state is bt.TerritoryState.ROUTE,
        )

    # {
    #   "責務": {"_chooser": "判定を固定した FullEngineChooser を作る"},
    #   "引数": {"state": "縄張りの状態", "specialist": "専門モデル", "fallback": "fallback", "opening": "定跡", "comparison": "MEDIUM の比較", "prefers": "優先側"},
    #   "戻り値": "FullEngineChooser"
    # }
    @classmethod
    def _chooser(cls, state, specialist, fallback=None, opening=None, comparison=False, prefers="specialist"):
        decision = cls._decision(state, comparison)
        return fc.FullEngineChooser(
            lambda position: decision,
            specialist,
            fallback=fallback,
            opening=opening,
            medium_prefers=prefers,
        )

    # {
    #   "責務": {"test_route_uses_opening_first": "ROUTE は定跡候補を先に使う"},
    #   "処理": ["定跡候補 x を置く", "ROUTE で選ぶ", "x が返り、集計が 1 件で fallback が 0 件であることを見る"]
    # }
    def test_route_uses_opening_first(self) -> None:
        chooser = self._chooser(bt.TerritoryState.ROUTE, FixedSource("a"), FixedSource("b"), FixedSource("x"))
        self.assertEqual(chooser(self.POSITION), "x")
        self.assertEqual((chooser.stats.total, chooser.stats.fallback_count), (1, 0))

    # {
    #   "責務": {"test_in_uses_specialist": "IN は専門モデルの手を使う"},
    #   "処理": ["専門モデルが a を返す", "IN で選ぶ", "a が返り、fallback は尋ねられないことを見る"]
    # }
    def test_in_uses_specialist(self) -> None:
        fallback = FixedSource("b")
        chooser = self._chooser(bt.TerritoryState.IN_TERRITORY, FixedSource("a"), fallback)
        self.assertEqual(chooser(self.POSITION), "a")
        self.assertEqual(fallback.calls, 0)

    # {
    #   "責務": {"test_specialist_illegal_falls_back": "専門モデルが合法手を返せない時、IN は fallback を使い、使用を記録する"},
    #   "処理": ["専門モデルが合法でない z を返す", "IN で選ぶ", "fallback の b が返り、fallback の件数が 1 になることを見る"]
    # }
    def test_specialist_illegal_falls_back(self) -> None:
        chooser = self._chooser(bt.TerritoryState.IN_TERRITORY, FixedSource("z"), FixedSource("b"))
        self.assertEqual(chooser(self.POSITION), "b")
        self.assertEqual((chooser.stats.total, chooser.stats.fallback_count), (1, 1))

    # {
    #   "責務": {"test_out_uses_fallback": "OUT は fallback の手を使う"},
    #   "処理": ["fallback が b を返す", "OUT で選ぶ", "b が返り、fallback の使用が 1 件になることを見る"]
    # }
    def test_out_uses_fallback(self) -> None:
        chooser = self._chooser(bt.TerritoryState.OUT_OF_TERRITORY, FixedSource("a"), FixedSource("b"))
        self.assertEqual(chooser(self.POSITION), "b")
        self.assertEqual(chooser.stats.fallback_rate(), 1.0)

    # {
    #   "責務": {"test_out_without_fallback_returns_none": "OUT で fallback が無ければ None を返し、集計は増やさない"},
    #   "処理": ["fallback を置かずに OUT で選ぶ", "None が返り、集計が 0 のままであることを見る"]
    # }
    def test_out_without_fallback_returns_none(self) -> None:
        chooser = self._chooser(bt.TerritoryState.OUT_OF_TERRITORY, FixedSource("a"))
        self.assertIsNone(chooser(self.POSITION))
        self.assertEqual(chooser.stats.total, 0)

    # {
    #   "責務": {"test_no_legal_moves_returns_none": "合法手が無い局面は None を返す"},
    #   "処理": ["合法手が空の局面で選ぶ", "None が返ることを見る"]
    # }
    def test_no_legal_moves_returns_none(self) -> None:
        chooser = self._chooser(bt.TerritoryState.IN_TERRITORY, FixedSource("a"))
        empty = lm.LegalPosition(sfen="SFEN_E w - 1", moves=())
        self.assertIsNone(chooser(empty))

    # {
    #   "責務": {"test_medium_comparison_default_is_specialist": "MEDIUM の比較は既定で専門モデルの手を選び、両方を記録する"},
    #   "処理": ["専門モデルが a、fallback が b を返す", "MEDIUM の比較で選ぶ", "a が返り、比較の件数が 1 で fallback の件数が 0 になることを見る"]
    # }
    def test_medium_comparison_default_is_specialist(self) -> None:
        chooser = self._chooser(bt.TerritoryState.NEAR_TERRITORY, FixedSource("a"), FixedSource("b"), comparison=True)
        self.assertEqual(chooser(self.POSITION), "a")
        self.assertEqual((chooser.stats.comparison_count, chooser.stats.fallback_count), (1, 0))

    # {
    #   "責務": {"test_medium_prefers_fallback": "優先側を fallback にすると fallback の手を選ぶ"},
    #   "処理": ["優先側を fallback にする", "MEDIUM の比較で選ぶ", "b が返り、fallback の使用が 1 件になることを見る"]
    # }
    def test_medium_prefers_fallback(self) -> None:
        chooser = self._chooser(
            bt.TerritoryState.NEAR_TERRITORY, FixedSource("a"), FixedSource("b"), comparison=True, prefers="fallback"
        )
        self.assertEqual(chooser(self.POSITION), "b")
        self.assertEqual(chooser.stats.fallback_count, 1)

    # {
    #   "責務": {"test_bad_medium_prefers_rejected": "既知でない優先側は作る時に拒否する"},
    #   "処理": ["優先側 random で作る", "ValueError になることを見る"]
    # }
    def test_bad_medium_prefers_rejected(self) -> None:
        with self.assertRaises(ValueError):
            self._chooser(bt.TerritoryState.IN_TERRITORY, FixedSource("a"), prefers="random")

    # {
    #   "責務": {"test_usi_session_resigns_when_no_choice": "USI 入口に繋ぐと、選べない時は投了の応答になる"},
    #   "処理": ["OUT で fallback が無い chooser を USI 入口に渡す", "go の応答が resign になることを見る"]
    # }
    def test_usi_session_resigns_when_no_choice(self) -> None:
        source = TableSource({("startpos",): self.POSITION})
        chooser = self._chooser(bt.TerritoryState.OUT_OF_TERRITORY, FixedSource("a"))
        session = ue.BankenUsiSession(source, chooser)
        out = io.StringIO()
        session.serve(["position startpos", "go"], out, io.StringIO())
        self.assertEqual(out.getvalue(), "bestmove resign\n")

    # {
    #   "責務": {"test_usi_session_plays_fallback_move": "USI 入口に繋ぐと、fallback の合法手が bestmove になる"},
    #   "処理": ["OUT で fallback が b を返す chooser を USI 入口に渡す", "go の応答が bestmove b になることを見る"]
    # }
    def test_usi_session_plays_fallback_move(self) -> None:
        source = TableSource({("startpos",): self.POSITION})
        chooser = self._chooser(bt.TerritoryState.OUT_OF_TERRITORY, FixedSource("a"), FixedSource("b"))
        session = ue.BankenUsiSession(source, chooser)
        out = io.StringIO()
        session.serve(["position startpos", "go"], out, io.StringIO())
        self.assertEqual(out.getvalue(), "bestmove b\n")


if __name__ == "__main__":
    unittest.main()
