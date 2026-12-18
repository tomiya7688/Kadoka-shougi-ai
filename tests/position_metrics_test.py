"""position_metrics コマンドの動作を確認する unittest。

責務: 平手の駒損・玉の周囲の利き数が0になること、玉の周囲に利きがある局面で手番側の利き数が数えられること、不正な --term や SFEN で exit 1 になることを検証する。
依存: kadoka_position_metrics（環境変数 KADOKA_POSITION_METRICS で指定したビルド済み実行ファイル）。
補足: 環境変数が未設定ならテストはスキップする。
"""

import os
import subprocess
import unittest

STARTPOS_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"

# 先手の玉 5i（5段9筋）の真上 5h に後手の金 g がある局面。
# 玉の周囲 4i・6i・4h・6h の4マスに後手の金の利きがあり、5h は後手の金が置いてあるだけで利いていない。
# 後手の金は先手の玉に対し、前（5i）・斜め前（4i・6i）・横（4h・6h）・後ろ（5g）に利く。
GOLD_NEAR_KING_SFEN = "4k4/9/9/9/9/9/9/4g4/4K4 b - 1"


class PositionMetricsTest(unittest.TestCase):
    """position_metrics の標準入出力と終了コードを確認するテスト。"""

    @classmethod
    def setUpClass(cls):
        cls.binary = os.environ.get("KADOKA_POSITION_METRICS")
        if not cls.binary:
            raise unittest.SkipTest("KADOKA_POSITION_METRICS が未設定です")

    def run_metrics(self, term, sfen=STARTPOS_SFEN):
        # {
        #   責務: [run_metrics: 実行ファイルへ SFEN を標準入力で渡し、結果を返す],
        #   引数: [term: --term の値] [sfen: 標準入力に流す SFEN 1行],
        #   戻り値: [completed: 終了コード・標準出力・標準エラーを持つ結果],
        #   副作用: [子プロセスを1つ起動する],
        #   エラー: [実行に失敗した場合は例外を送出する]
        # }
        return subprocess.run(
            [self.binary, "--term", term],
            input=sfen + "\n",
            capture_output=True,
            text=True,
            check=False,
            timeout=30,
        )

    def test_startpos_material_is_zero(self):
        result = self.run_metrics("material")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "0\n")

    def test_startpos_king_safety_is_zero(self):
        # 初期局面では後手の駒の利きが先手の玉の周囲8マスに届かない。
        result = self.run_metrics("king_safety")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "0\n")

    def test_king_safety_counts_enemy_attacked_neighbors(self):
        # 手番の先手の玉 5i の周囲で、後手の金 5h の利きがある 4i・6i・4h・6h の4マスを数える。
        result = self.run_metrics("king_safety", sfen=GOLD_NEAR_KING_SFEN)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "4\n")

    def test_king_safety_uses_side_to_move(self):
        # 手番が後手に変わると、数える玉は後手の玉 5a になる。先手の金 g の利きは後手の玉の周囲に届かないので 0。
        sfen = GOLD_NEAR_KING_SFEN.replace(" b - 1", " w - 1")
        result = self.run_metrics("king_safety", sfen=sfen)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "0\n")

    def test_unknown_term_exits_1(self):
        result = self.run_metrics("mobility")
        self.assertEqual(result.returncode, 1)
        self.assertNotEqual(result.stderr, "")

    def test_king_safety_without_king_exits_1(self):
        # 手番側の玉が盤上に無い局面は値を決められないので、0 で誤魔化さず exit 1 にする。
        result = self.run_metrics("king_safety", sfen="9/9/9/9/9/9/9/9/9 b - 1")
        self.assertEqual(result.returncode, 1)
        self.assertNotEqual(result.stderr, "")

    def test_invalid_sfen_exits_1(self):
        result = self.run_metrics("material", sfen="not-a-sfen")
        self.assertEqual(result.returncode, 1)
        self.assertNotEqual(result.stderr, "")


if __name__ == "__main__":
    unittest.main()
