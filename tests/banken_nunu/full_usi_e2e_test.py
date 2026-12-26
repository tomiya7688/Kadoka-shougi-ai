"""番犬ヌーヌーの Full Engine と fallback の統合を、実物の合法手の出所（C++ core）で USI 対局として確かめる検査（#514）。

使い方: python3 tests/banken_nunu/full_usi_e2e_test.py <kadoka_banken_nunu_legal のパス>
環境変数 KADOKA_BANKEN_NUNU_LEGAL でも指定できる。指定が無ければ検査は失敗する（skip はしない）。
専門モデルと縄張りの判定の供給元は未実装のため、検査用の固定の出所と判定を使う（依存: #508、#202）。
"""

from __future__ import annotations

import io
import os
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import full_chooser as fc  # noqa: E402
import legal_moves as lm  # noqa: E402
import usi_entry as ue  # noqa: E402

# 実物の検査で使う実行ファイルのパス。引数が環境変数より優先する。
BINARY: Path | None = None


# {
#   "責務": {"ListSource": "合法手の末尾（または先頭）を選ぶ検査用の出所を作る"},
#   "フィールド": {"pick": "'last' なら末尾、'first' なら先頭の手を返す。None なら候補なし", "calls": "尋ねられた回数"}
# }
class ListSource:
    def __init__(self, pick: str | None) -> None:
        self.pick = pick
        self.calls = 0

    # {
    #   "責務": {"select_move": "合法手の末尾か先頭を返す（候補なしの時は None）"},
    #   "引数": {"position_id": "局面の識別子（使わない）", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ手。候補なしは None"},
    #   "副作用": "尋ねられた回数を 1 増やす"
    # }
    def select_move(self, position_id: str, legal_moves) -> str | None:
        self.calls += 1
        if self.pick is None or not legal_moves:
            return None
        return legal_moves[-1] if self.pick == "last" else legal_moves[0]


# {
#   "責務": {"FullUsiE2ETest": "実物の合法手の出所と FullEngineChooser と USI 入口を繋ぎ、bestmove が合法手になることを確かめる"},
#   "処理": ["判定を IN_TERRITORY に固定して専門モデルの手を見る", "専門モデルが無い時に fallback の手を見る", "棋譜つきの局面でも確かめる", "既定の入口が投了することを確かめる"],
#   "補足": ["期待値は合法手の列の末尾・先頭で決める", "将棋の名前は使わず、USI の手の文字列で検査する"]
# }
class FullUsiE2ETest(unittest.TestCase):
    # {
    #   "責務": {"_chooser": "判定を固定し、実物の出所に繋いだ FullEngineChooser を作る"},
    #   "引数": {"specialist": "専門モデル", "fallback": "fallback（無ければ None）"},
    #   "戻り値": "FullEngineChooser"
    # }
    @staticmethod
    def _chooser(specialist, fallback=None) -> fc.FullEngineChooser:
        decision = bt.TerritoryDecision(
            state=bt.TerritoryState.IN_TERRITORY,
            match_kind=bt.MatchKind.NONE,
            familiarity_level=bt.FamiliarityLevel.HIGH,
            fallback_comparison=False,
            reason="検査用",
            on_route=False,
        )
        return fc.FullEngineChooser(lambda position: decision, specialist, fallback=fallback)

    # {
    #   "責務": {"_session": "実物の出所と chooser を USI 入口に繋ぐ"},
    #   "引数": {"chooser": "着手を選ぶ関数"},
    #   "戻り値": "BankenUsiSession"
    # }
    @staticmethod
    def _session(chooser) -> ue.BankenUsiSession:
        if BINARY is None:
            # 通過扱いにしないため、skip ではなく失敗にする。
            raise AssertionError(
                "kadoka_banken_nunu_legal のパスが指定されていません。"
                "CMake の ctest 経由で実行するか、引数または環境変数 KADOKA_BANKEN_NUNU_LEGAL で指定してください"
            )
        return ue.BankenUsiSession(lm.LegalMoveSource(BINARY), chooser)

    # {
    #   "責務": {"test_specialist_move_over_usi": "IN の局面で専門モデルの手が bestmove になり、readyok と usiok も返る"},
    #   "処理": ["平手の合法手を実物から得る", "専門モデルは末尾の手を返す", "go の応答が末尾の手であることを見る"]
    # }
    def test_specialist_move_over_usi(self) -> None:
        start = lm.LegalMoveSource(BINARY).query(["startpos"])
        specialist = ListSource("last")
        session = self._session(self._chooser(specialist, ListSource("first")))
        out = io.StringIO()
        session.serve(["usi", "isready", "position startpos", "go"], out, io.StringIO())
        self.assertEqual(out.getvalue(), f"id name BankenNunu\nid author Tomiya\nusiok\nreadyok\nbestmove {start.moves[-1]}\n")
        self.assertEqual(specialist.calls, 1)
        self.assertEqual(session.chooser.stats.fallback_count, 0)

    # {
    #   "責務": {"test_fallback_move_over_usi": "専門モデルが手を返せない時、fallback の手が bestmove になり、使用が記録される"},
    #   "処理": ["専門モデルが None を返す", "fallback は先頭の手を返す", "go の応答が先頭の手で、fallback の使用が 1 件になることを見る"]
    # }
    def test_fallback_move_over_usi(self) -> None:
        start = lm.LegalMoveSource(BINARY).query(["startpos"])
        session = self._session(self._chooser(ListSource(None), ListSource("first")))
        out = io.StringIO()
        session.serve(["position startpos", "go"], out, io.StringIO())
        self.assertEqual(out.getvalue(), f"bestmove {start.moves[0]}\n")
        self.assertEqual((session.chooser.stats.total, session.chooser.stats.fallback_count), (1, 1))

    # {
    #   "責務": {"test_position_with_moves_over_usi": "棋譜つきの局面でも、合法手の中から bestmove が選ばれる"},
    #   "処理": ["7g7f の後の局面の合法手を実物から得る", "専門モデルは末尾を返す", "bestmove が後手の合法手の末尾であることを見る"]
    # }
    def test_position_with_moves_over_usi(self) -> None:
        after = lm.LegalMoveSource(BINARY).query(["startpos", "moves", "7g7f"])
        session = self._session(self._chooser(ListSource("last")))
        out = io.StringIO()
        session.serve(["position startpos moves 7g7f", "go"], out, io.StringIO())
        self.assertEqual(out.getvalue(), f"bestmove {after.moves[-1]}\n")
        self.assertEqual(after.sfen.split()[1], "w")

    # {
    #   "責務": {"test_main_resigns_until_connected": "既定の入口は未接続の旨を標準エラーに書き、go に投了を返す"},
    #   "処理": ["main に実物のパスと USI の行を渡す", "終了コードが 0 であること、投了の応答と未接続の報告を見る"]
    # }
    def test_main_resigns_until_connected(self) -> None:
        if BINARY is None:
            raise AssertionError("kadoka_banken_nunu_legal のパスが指定されていません")
        out = io.StringIO()
        err = io.StringIO()
        stdin = io.StringIO("usi\nisready\nposition startpos\ngo\nquit\n")
        code = ue.main(["--legal", str(BINARY)], stdin, out, err)
        self.assertEqual(code, 0)
        self.assertIn("usiok", out.getvalue())
        self.assertTrue(out.getvalue().endswith("bestmove resign\n"))
        self.assertIn("未接続", err.getvalue())


# {
#   "責務": {"resolve_binary": "検査する実行ファイルのパスを引数か環境変数から得る"},
#   "引数": {"argv": "コマンドライン引数の一覧"},
#   "戻り値": {"path": "実行ファイルのパス。指定が無ければ None"}
# }
def resolve_binary(argv: list[str]) -> Path | None:
    if len(argv) >= 2:
        return Path(argv[1])
    value = os.environ.get("KADOKA_BANKEN_NUNU_LEGAL")
    return Path(value) if value else None


if __name__ == "__main__":
    BINARY = resolve_binary(sys.argv)
    # unittest に渡す引数から、実行ファイルのパスを除く
    unittest.main(argv=[sys.argv[0]])
