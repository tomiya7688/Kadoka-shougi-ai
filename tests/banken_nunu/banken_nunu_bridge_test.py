#!/usr/bin/env python3
"""kadoka_banken_nunu_bridge の opening 動作を検査する（#509）。

引数: 1 番目に kadoka_banken_nunu_bridge の実行ファイルのパスを取る。
定跡 TSV の検査（項目数・合法手・信頼度と重みの範囲・重複・SFEN の一致）と、
標準入力の問い合わせへの応答（USI TAB 信頼度 TAB 重み の行と END）を確かめる。
"""

import pathlib
import subprocess
import sys
import tempfile
import unittest

# 検査に使う実行ファイルのパス（引数で受け取る）。
BRIDGE = ""

# 平手の SFEN（手数 1）。
STARTPOS = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"

# 手数だけ違う平手の SFEN（同じ局面の識別子に別の SFEN が付く例）。
STARTPOS_PLY2 = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 2"


# 定跡 TSV を一時ファイルに書き、実行ファイルを opening で起動する。
# {
#   "責務": {"run_bridge": "定跡 TSV を書き、kadoka_banken_nunu_bridge を起動して結果を返す"},
#   "処理": ["一時ディレクトリに定跡 TSV を書く", "opening と定跡のパスで起動する", "標準入力と終了コードを返す"],
#   "引数": {"book_text": "定跡 TSV の全文", "stdin_text": "標準入力の全文"},
#   "戻り値": {"result": "subprocess の結果（returncode・stdout・stderr）"},
#   "副作用": ["一時ディレクトリを作って消す"],
#   "エラー": {"なし": "起動の失敗は CalledProcessError 以外の例外として伝わる"}
# }
def run_bridge(book_text: str, stdin_text: str) -> subprocess.CompletedProcess:
    with tempfile.TemporaryDirectory() as tmp:
        book = pathlib.Path(tmp) / "book.tsv"
        book.write_text(book_text, encoding="utf-8")
        return subprocess.run(
            [BRIDGE, "opening", str(book)],
            input=stdin_text,
            capture_output=True,
            text=True,
            timeout=60,
        )


class BankenNunuBridgeTest(unittest.TestCase):
    # 正しい定跡 TSV の 2 手（7g7f・2g2f）を用意する。
    VALID_BOOK = (
        f"startpos\t{STARTPOS}\t7g7f\t0.5\t2\n"
        f"startpos\t{STARTPOS}\t2g2f\t0.25\t1\n"
    )

    # 正しい定跡では、候補を登録順に USI TAB 信頼度 TAB 重み で返し、END で区切る。
    def test_answers_candidates_in_order_then_end(self):
        result = run_bridge(self.VALID_BOOK, "startpos\nunknown\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            result.stdout,
            "7g7f\t0.5\t2\n2g2f\t0.25\t1\nEND\nEND\n",
        )

    # 定跡に無い局面は候補なしで END だけを返す。
    def test_unknown_position_returns_only_end(self):
        result = run_bridge(self.VALID_BOOK, "no-such-position\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "END\n")

    # SFEN の局面で合法でない USI は失敗する。
    def test_illegal_usi_fails(self):
        result = run_bridge(f"startpos\t{STARTPOS}\t7g7e\t0.5\t1\n", "startpos\n")
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")

    # 項目数が 5 でなければ失敗する。
    def test_wrong_field_count_fails(self):
        result = run_bridge(f"startpos\t{STARTPOS}\t7g7f\t0.5\n", "startpos\n")
        self.assertEqual(result.returncode, 1)

    # 信頼度が 0 から 1 の範囲外なら失敗する。
    def test_confidence_out_of_range_fails(self):
        result = run_bridge(f"startpos\t{STARTPOS}\t7g7f\t1.5\t1\n", "startpos\n")
        self.assertEqual(result.returncode, 1)

    # 重みが負なら失敗する。
    def test_negative_weight_fails(self):
        result = run_bridge(f"startpos\t{STARTPOS}\t7g7f\t0.5\t-1\n", "startpos\n")
        self.assertEqual(result.returncode, 1)

    # 同じ局面の識別子に別の SFEN があれば失敗する。
    def test_same_key_with_different_sfen_fails(self):
        book = f"startpos\t{STARTPOS}\t7g7f\t0.5\t1\nstartpos\t{STARTPOS_PLY2}\t2g2f\t0.5\t1\n"
        result = run_bridge(book, "startpos\n")
        self.assertEqual(result.returncode, 1)

    # 同じ局面に同じ手が 2 回あれば失敗する。
    def test_duplicate_move_fails(self):
        book = f"startpos\t{STARTPOS}\t7g7f\t0.5\t1\nstartpos\t{STARTPOS}\t7g7f\t0.2\t1\n"
        result = run_bridge(book, "startpos\n")
        self.assertEqual(result.returncode, 1)

    # 問い合わせの行が空なら失敗する。
    def test_empty_query_line_fails(self):
        result = run_bridge(self.VALID_BOOK, "startpos\n\n")
        self.assertEqual(result.returncode, 1)

    # 引数が opening でなければ使い方を出して失敗する。
    def test_unknown_mode_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            book = pathlib.Path(tmp) / "book.tsv"
            book.write_text(self.VALID_BOOK, encoding="utf-8")
            result = subprocess.run(
                [BRIDGE, "dataset-add", str(book)],
                input="startpos\n",
                capture_output=True,
                text=True,
                timeout=60,
            )
        self.assertEqual(result.returncode, 1)

    # 定跡ファイルが無ければ失敗する。
    def test_missing_book_file_fails(self):
        result = subprocess.run(
            [BRIDGE, "opening", "/nonexistent/kadoka_bridge_book.tsv"],
            input="startpos\n",
            capture_output=True,
            text=True,
            timeout=60,
        )
        self.assertEqual(result.returncode, 1)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("使い方: banken_nunu_bridge_test.py <kadoka_banken_nunu_bridge>", file=sys.stderr)
        sys.exit(2)
    BRIDGE = sys.argv[1]
    unittest.main(argv=[sys.argv[0]])
