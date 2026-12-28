#!/usr/bin/env python3
"""番犬ヌーヌーの Python 側 bridge（OpeningBridge）を検査する（#509）。

引数: 1 番目に kadoka_banken_nunu_bridge の実行ファイルのパスを取る。
定跡 TSV を書いて実行ファイルを起動し、問い合わせの応答（候補の順・未登録の局面・同じ子プロセスの使い回し）と、
不正な入力の拒否（空の識別子・タブを含む識別子・不正な定跡）を確かめる。
"""

import json
import pathlib
import sys
import tempfile
import unittest

REPO = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import registry_bridge as rb  # noqa: E402

# 検査に使う実行ファイルのパス（引数で受け取る）。
BRIDGE = ""

# 平手の SFEN（手数 1）。
STARTPOS = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"

# 定跡 TSV の全文（2 手の候補を持つ局面）。
VALID_BOOK = f"startpos\t{STARTPOS}\t7g7f\t0.5\t2\nstartpos\t{STARTPOS}\t2g2f\t0.25\t1\n"


# 定跡 TSV を一時ファイルに書き、その中で検査の本体を実行する。
# {
#   "責務": {"_with_book": "定跡 TSV を一時ディレクトリに書き、そのパスを使う処理へ渡す"},
#   "引数": {"book_text": "定跡 TSV の全文", "action": "定跡のパスを受け取る関数"},
#   "戻り値": {"result": "action の戻り値"},
#   "副作用": ["一時ディレクトリを作って消す"]
# }
def _with_book(book_text: str, action):
    with tempfile.TemporaryDirectory() as tmp:
        book = pathlib.Path(tmp) / "book.tsv"
        book.write_text(book_text, encoding="utf-8")
        return action(book)


class OpeningBridgeTest(unittest.TestCase):
    # 登録順の候補を USI・信頼度・重みの組で返し、未登録の局面は空の組を返す。
    def test_returns_candidates_in_order_and_empty_for_unknown(self):
        def action(book):
            with rb.OpeningBridge(pathlib.Path(BRIDGE), book) as bridge:
                found = bridge.candidates("startpos")
                missing = bridge.candidates("no-such-position")
            return found, missing

        found, missing = _with_book(VALID_BOOK, action)
        self.assertEqual(
            found,
            (rb.OpeningBridgeCandidate("7g7f", 0.5, 2.0), rb.OpeningBridgeCandidate("2g2f", 0.25, 1.0)),
        )
        self.assertEqual(missing, ())

    # 同じ子プロセスで複数回問い合わせても、各問い合わせの応答が混ざらない。
    def test_repeated_queries_share_one_process(self):
        def action(book):
            with rb.OpeningBridge(pathlib.Path(BRIDGE), book) as bridge:
                return [bridge.candidates("startpos"), bridge.candidates("x"), bridge.candidates("startpos")]

        first, second, third = _with_book(VALID_BOOK, action)
        self.assertEqual(len(first), 2)
        self.assertEqual(second, ())
        self.assertEqual(first, third)

    # close は正常終了で 0 を返す。
    def test_close_returns_zero(self):
        def action(book):
            bridge = rb.OpeningBridge(pathlib.Path(BRIDGE), book)
            bridge.candidates("startpos")
            return bridge.close()

        self.assertEqual(_with_book(VALID_BOOK, action), 0)

    # 空の識別子は子プロセスへ送る前に ValueError にする。
    def test_empty_position_id_is_rejected(self):
        def action(book):
            with rb.OpeningBridge(pathlib.Path(BRIDGE), book) as bridge:
                with self.assertRaises(ValueError):
                    bridge.candidates("")

        _with_book(VALID_BOOK, action)

    # タブや改行を含む識別子は、行の形式を壊すため ValueError にする。
    def test_position_id_with_tab_or_newline_is_rejected(self):
        def action(book):
            with rb.OpeningBridge(pathlib.Path(BRIDGE), book) as bridge:
                with self.assertRaises(ValueError):
                    bridge.candidates("a\tb")
                with self.assertRaises(ValueError):
                    bridge.candidates("a\nb")

        _with_book(VALID_BOOK, action)

    # 定跡が不正なら、実行ファイルが終了コード 1 で終わり、問い合わせは RuntimeError になる。
    def test_invalid_book_raises_runtime_error(self):
        def action(book):
            bridge = rb.OpeningBridge(pathlib.Path(BRIDGE), book)
            try:
                with self.assertRaises(RuntimeError) as raised:
                    bridge.candidates("startpos")
                self.assertIn("終了コード 1", str(raised.exception))
            finally:
                bridge.close()

        _with_book(f"startpos\t{STARTPOS}\t7g7e\t0.5\t1\n", action)


# 7g7f・3c3d・2g2f を指した後の局面。
AFTER_2G2F = "lnsgkgsnl/1r5b1/pppppp1pp/6p2/9/2P4P1/PP1PPPP1P/1B5R1/LNSGKGSNL w - 4"


# {
#   "責務": {"ImportTerritoryTest": "実際の合法手による縄張りの取り込みと anchor 到達の走査を確かめる"},
#   "処理": ["到達する設定を取り込む", "到達しない anchor・合法でない手を拒否する", "コマンドの終了コードを確かめる"]
# }
class ImportTerritoryTest(unittest.TestCase):
    # {
    #   "責務": {"_import": "縄張りの設定を一時ファイルに書き、そのパスを処理へ渡す"},
    #   "引数": {"route": "正規経路", "action": "設定のパスを受け取る関数"},
    #   "戻り値": {"result": "action の戻り値"},
    #   "副作用": ["一時ディレクトリを作って消す"]
    # }
    @staticmethod
    def _import(route, action):
        spec = {
            "territory_id": "t_real",
            "ruleset": "std",
            "canonical_routes": [route],
            "anchor_sfens": [AFTER_2G2F],
            "allowed_variations": [],
            "max_opening_ply": 6,
        }
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp) / "territory.json"
            path.write_text(json.dumps(spec), encoding="utf-8")
            return action(path)

    # {
    #   "責務": {"test_route_reaching_anchor_is_imported": "合法な経路が anchor に到達すれば取り込めることを確かめる"}
    # }
    def test_route_reaching_anchor_is_imported(self):
        territory, plies = self._import(
            ["7g7f", "3c3d", "2g2f"], lambda path: rb.import_territory(pathlib.Path(BRIDGE), path)
        )
        self.assertEqual(territory.territory_id, "t_real")
        self.assertEqual(plies, (3,))
        self.assertEqual(self._import(["7g7f", "3c3d", "2g2f"], lambda p: rb.main([str(p), "--bridge", BRIDGE])), 0)

    # {
    #   "責務": {"test_unreachable_or_illegal_route_is_rejected": "anchor に届かない経路と合法でない手を拒否することを確かめる"}
    # }
    def test_unreachable_or_illegal_route_is_rejected(self):
        for route in (["7g7f", "3c3d"], ["7g7e"], ["7g7f", "7f7e"]):
            with self.subTest(route=route), self.assertRaises(ValueError):
                self._import(route, lambda path: rb.import_territory(pathlib.Path(BRIDGE), path))
        self.assertEqual(self._import(["7g7e"], lambda p: rb.main([str(p), "--bridge", BRIDGE])), 1)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("使い方: banken_nunu_registry_bridge_test.py <kadoka_banken_nunu_bridge>", file=sys.stderr)
        sys.exit(2)
    BRIDGE = sys.argv[1]
    unittest.main(argv=[sys.argv[0]])
