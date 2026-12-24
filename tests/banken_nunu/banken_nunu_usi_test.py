"""番犬ヌーヌーの USI 入口と合法手の出所の検査（標準ライブラリの unittest のみを使う）。

使い方: python3 tests/banken_nunu/banken_nunu_usi_test.py <kadoka_banken_nunu_legal のパス>
環境変数 KADOKA_BANKEN_NUNU_LEGAL でも指定できる。指定が無ければ実物の検査は失敗する（skip はしない）。
"""

from __future__ import annotations

import io
import os
import sys
import unittest
from pathlib import Path
from typing import Sequence

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import legal_moves as lm  # noqa: E402
import usi_entry as ue  # noqa: E402

# 実物の検査で使う実行ファイルのパス。引数が環境変数より優先する。
BINARY: Path | None = None

# 平手の初期局面の合法手の数（将棋の標準的な値）。
STARTPOS_LEGAL_COUNT = 30


# {
#   "責務": {"FakeSource": "C++ の代わりに、位置の語を辞書で引く合法手の出所を作る"},
#   "フィールド": {"table": "語の列（タプル）から LegalPosition への対応"},
#   "処理": ["query で語の列を引く", "登録が無ければ LegalMoveError を出す"],
#   "補足": ["合法手の正しさは実物の検査（C++）で確かめ、ここでは USI の振る舞いだけを確かめる"]
# }
class FakeSource:
    # {
    #   "責務": {"__init__": "対応の表を保持する"},
    #   "引数": {"table": "語の列から LegalPosition への対応"},
    #   "戻り値": []
    # }
    def __init__(self, table: dict[tuple[str, ...], lm.LegalPosition]) -> None:
        self.table = table
        self.queries: list[tuple[str, ...]] = []

    # {
    #   "責務": {"query": "語の列に対応する局面を返す"},
    #   "処理": ["問い合わせを記録する", "表を引く", "無ければ LegalMoveError"],
    #   "引数": {"position_tokens": "position の後ろの語"},
    #   "戻り値": {"position": "対応する LegalPosition"},
    #   "エラー": {"LegalMoveError": "表に無い語の列"}
    # }
    def query(self, position_tokens: Sequence[str]) -> lm.LegalPosition:
        key = tuple(position_tokens)
        self.queries.append(key)
        if key not in self.table:
            raise lm.LegalMoveError("表に無い局面です")
        return self.table[key]


# {
#   "責務": {"BankenUsiEntryTest": "USI の応答・局面の追跡・投了の扱い・実物の合法手を確かめる"},
#   "処理": ["fake の合法手源で USI の振る舞いを確かめる", "実行ファイルが指定された時だけ実物の合法手を確かめる"],
#   "補足": ["期待値は手で書く", "chooser は局面を受けて手を返す小さな関数にする"]
# }
class BankenUsiEntryTest(unittest.TestCase):
    # {
    #   "責務": {"_fake": "startpos と 1 手進んだ局面を持つ fake の合法手源を作る"},
    #   "戻り値": "FakeSource"
    # }
    @staticmethod
    def _fake() -> FakeSource:
        start = lm.LegalPosition(sfen="START_SFEN b - 1", moves=("7g7f", "2g2f", "1g1f"))
        after = lm.LegalPosition(sfen="AFTER_SFEN w - 2", moves=("3c3d", "8c8d"))
        return FakeSource({("startpos",): start, ("startpos", "moves", "7g7f"): after})

    # {
    #   "責務": {"_run": "USI の行を流し、応答の文字列を返す"},
    #   "引数": {"session": "BankenUsiSession", "lines": "入力の行"},
    #   "戻り値": {"output": "標準出力の内容", "errors": "標準エラーの内容"}
    # }
    @staticmethod
    def _run(session: ue.BankenUsiSession, lines: list[str]) -> tuple[str, str]:
        out = io.StringIO()
        err = io.StringIO()
        session.serve(lines, out, err)
        return out.getvalue(), err.getvalue()

    # {
    #   "責務": {"test_handshake": "usi と isready に決まった応答を返すことを確かめる"},
    #   "処理": ["usi を流す", "isready を流す", "応答を見る"]
    # }
    def test_handshake(self) -> None:
        session = ue.BankenUsiSession(self._fake(), lambda p: None)
        out, _ = self._run(session, ["usi", "isready", "quit"])
        self.assertEqual(out, "id name BankenNunu\nid author Tomiya\nusiok\nreadyok\n")

    # {
    #   "責務": {"test_go_returns_chosen_legal_move": "chooser が合法手を返せば、その手を bestmove にすることを確かめる"},
    #   "処理": ["startpos で go を流す", "chooser は 2g2f を返す", "bestmove 2g2f を見る"]
    # }
    def test_go_returns_chosen_legal_move(self) -> None:
        session = ue.BankenUsiSession(self._fake(), lambda p: "2g2f")
        out, _ = self._run(session, ["position startpos", "go"])
        self.assertEqual(out, "bestmove 2g2f\n")

    # {
    #   "責務": {"test_chooser_sees_position_after_moves": "moves の後の局面を chooser が受け取ることを確かめる"},
    #   "処理": ["moves 7g7f の position を流す", "chooser が受け取った SFEN と手を記録する", "AFTER_SFEN と 3c3d を見る"]
    # }
    def test_chooser_sees_position_after_moves(self) -> None:
        seen: list[lm.LegalPosition] = []

        def chooser(position: lm.LegalPosition) -> str | None:
            seen.append(position)
            return position.moves[0]

        session = ue.BankenUsiSession(self._fake(), chooser)
        out, _ = self._run(session, ["position startpos moves 7g7f", "go"])
        self.assertEqual(out, "bestmove 3c3d\n")
        self.assertEqual(seen[0].sfen, "AFTER_SFEN w - 2")

    # {
    #   "責務": {"test_illegal_choice_resigns": "chooser が合法でない手を返したら投了することを確かめる"},
    #   "処理": ["chooser が 9z9y を返す", "bestmove resign を見る"]
    # }
    def test_illegal_choice_resigns(self) -> None:
        session = ue.BankenUsiSession(self._fake(), lambda p: "9z9y")
        out, _ = self._run(session, ["position startpos", "go"])
        self.assertEqual(out, "bestmove resign\n")

    # {
    #   "責務": {"test_none_choice_resigns": "chooser が手を選べない（None）時は投了することを確かめる"},
    #   "処理": ["chooser が None を返す", "bestmove resign を見る"]
    # }
    def test_none_choice_resigns(self) -> None:
        session = ue.BankenUsiSession(self._fake(), lambda p: None)
        out, _ = self._run(session, ["position startpos", "go"])
        self.assertEqual(out, "bestmove resign\n")

    # {
    #   "責務": {"test_bad_position_keeps_previous": "不正な position で前の局面を保ち、報告を出すことを確かめる"},
    #   "処理": ["moves 7g7f で局面を進める", "表に無い position を流す", "go の手が前の局面の手であることを見る", "標準エラーに報告があることを見る"]
    # }
    def test_bad_position_keeps_previous(self) -> None:
        session = ue.BankenUsiSession(self._fake(), lambda p: p.moves[0])
        out, err = self._run(session, ["position startpos moves 7g7f", "position startpos moves 9z9y", "go"])
        self.assertEqual(out, "bestmove 3c3d\n")
        self.assertIn("position を読めませんでした", err)

    # {
    #   "責務": {"test_no_legal_moves_resigns": "合法手が無い局面では投了することを確かめる"},
    #   "処理": ["合法手の空の局面を表に入れる", "go の応答が resign であることを見る"]
    # }
    def test_no_legal_moves_resigns(self) -> None:
        source = FakeSource({("startpos",): lm.LegalPosition(sfen="MATED b - 1", moves=())})
        session = ue.BankenUsiSession(source, lambda p: "1g1f")
        out, _ = self._run(session, ["go"])
        self.assertEqual(out, "bestmove resign\n")

    # {
    #   "責務": {"test_source_failure_resigns": "合法手の問い合わせが失敗したら投了することを確かめる"},
    #   "処理": ["表に無い startpos のまま go を流す", "bestmove resign を見る"]
    # }
    def test_source_failure_resigns(self) -> None:
        session = ue.BankenUsiSession(FakeSource({}), lambda p: "1g1f")
        out, _ = self._run(session, ["go"])
        self.assertEqual(out, "bestmove resign\n")

    # {
    #   "責務": {"test_legal_source_real_binary": "実行ファイルの合法手が、平手の 30 手と 1 手後の応手を返すことを確かめる"},
    #   "処理": [
    #     "実行ファイルが無ければ skip せず失敗させる",
    #     "startpos の合法手の数を見る",
    #     "7g7f の後の局面が後手番で、3c3d を含むことを見る",
    #     "平手で 1a1b（先手の番に後手の駒を動かす手）は不正として LegalMoveError になることを見る"
    #   ]
    # }
    def test_legal_source_real_binary(self) -> None:
        if BINARY is None:
            # 通過扱いにしないため、skip ではなく失敗にする。
            # 実行ファイルは CMake の add_test（$<TARGET_FILE:kadoka_banken_nunu_legal>）から引数で渡る前提。
            self.fail(
                "kadoka_banken_nunu_legal のパスが指定されていません。"
                "CMake の ctest 経由で実行するか、引数または環境変数 KADOKA_BANKEN_NUNU_LEGAL で指定してください"
            )
        source = lm.LegalMoveSource(BINARY)
        start = source.query(["startpos"])
        self.assertEqual(len(start.moves), STARTPOS_LEGAL_COUNT)
        self.assertIn("7g7f", start.moves)
        after = source.query(["startpos", "moves", "7g7f"])
        self.assertEqual(after.sfen.split()[1], "w")
        self.assertIn("3c3d", after.moves)
        with self.assertRaises(lm.LegalMoveError):
            source.query(["startpos", "moves", "1a1b"])

    # {
    #   "責務": {"test_usi_session_real_binary": "実物の C++ core を合法手の出所にして、USI の対局の応答を端から端まで確かめる"},
    #   "処理": [
    #     "実物の出所で BankenUsiSession を作り、chooser は合法手の先頭を返す",
    #     "position 7g7f の後の go で、実物の合法手の先頭が bestmove になることを見る",
    #     "不正な position は前の局面を保ち、標準エラーに報告することを見る",
    #     "chooser が None を返した時は resign になることを見る"
    #   ],
    #   "エラー": {"BINARY が無い": "skip ではなく失敗にする（#514）"}
    # }
    def test_usi_session_real_binary(self) -> None:
        if BINARY is None:
            # 通過扱いにしないため、skip ではなく失敗にする。
            self.fail("kadoka_banken_nunu_legal のパスが指定されていません（#514）")
        source = lm.LegalMoveSource(BINARY)
        expected = source.query(["startpos", "moves", "7g7f"]).moves[0]
        # 先頭の合法手を選ぶ chooser で、実物の局面から手が返ることを確かめる
        session = ue.BankenUsiSession(source, lambda p: p.moves[0])
        out, _ = self._run(session, ["position startpos moves 7g7f", "go", "quit"])
        self.assertEqual(out, f"bestmove {expected}\n")
        # 不正な position は前の局面（7g7f の後）を保ち、go は同じ手を返す
        session = ue.BankenUsiSession(source, lambda p: p.moves[0])
        out, err = self._run(session, ["position startpos moves 7g7f", "position startpos moves 1a1b", "go", "quit"])
        self.assertEqual(out, f"bestmove {expected}\n")
        self.assertIn("position を読めませんでした", err)
        # chooser が None を返した時は投了する
        session = ue.BankenUsiSession(source, lambda p: None)
        out, _ = self._run(session, ["position startpos", "go", "quit"])
        self.assertEqual(out, "bestmove resign\n")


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
    # unittest に引数を渡さないよう、実行ファイルの引数を取り除く。
    sys.argv = sys.argv[:1]
    unittest.main()
