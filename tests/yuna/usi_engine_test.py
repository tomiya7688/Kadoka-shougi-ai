"""ユナの USI エンジン（usi_engine.py）の検査: 応答の形式・不正な手の扱い・bundle の形式（Issue #316）。"""

from __future__ import annotations

import support  # noqa: F401  (tools の import 経路を設定する)
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import shogi
import torch

from privileged_distill.student import StudentNet
from yuna.bundle import load_bundle, save_bundle
from yuna.shogi_codec import N_IN, POLICY_DIM

ENGINE = Path(__file__).resolve().parents[2] / "tools" / "yuna" / "usi_engine.py"
# テスト用の小さい構造（学習しないので重みは乱数）
WIDTH = 2
DEPTH = 1


# {
#   "責務": {"run_engine": "usi_engine.py を起動し、コマンドの列を送って応答の行を返す"},
#   "処理": ["bundle を一時ファイルに保存し、エンジンへ標準入力で送る", "終了まで待ち、標準出力の行を返す"],
#   "引数": {"bundle": "bundle のパス", "lines": "送るコマンドの列"},
#   "戻り値": {"out": "標準出力の行の列", "err": "標準エラーの文字列"}
# }
def run_engine(bundle: Path, lines):
    proc = subprocess.run(
        [sys.executable, str(ENGINE), "--model", str(bundle)],
        input="\n".join(lines) + "\n",
        capture_output=True,
        text=True,
        encoding="utf-8",
        timeout=120,
    )
    return proc.stdout.splitlines(), proc.stderr


class UsiEngineTest(unittest.TestCase):
    # {
    #   "責務": {"test_usi_handshake_and_bestmove_is_legal": "usi・isready の応答と、go の指し手が平手の合法手であることを確かめる"},
    #   "処理": ["bundle を作って startpos の後に go を送り、bestmove が合法手であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_usi_handshake_and_bestmove_is_legal(self):
        torch.manual_seed(0)
        with tempfile.TemporaryDirectory() as tmp:
            bundle = Path(tmp) / "m.bundle"
            save_bundle(bundle, StudentNet(N_IN, POLICY_DIM, WIDTH, DEPTH), N_IN, POLICY_DIM, WIDTH, DEPTH)
            out, _ = run_engine(bundle, ["usi", "isready", "position startpos moves 7g7f 3c3d", "go nodes 1", "quit"])
        self.assertIn("usiok", out)
        self.assertIn("readyok", out)
        best = [l for l in out if l.startswith("bestmove ")]
        self.assertEqual(len(best), 1)
        board = shogi.Board()
        for text in ["7g7f", "3c3d"]:
            board.push(shogi.Move.from_usi(text))
        move = shogi.Move.from_usi(best[0].split()[1])
        self.assertIn(move, list(board.legal_moves))

    # {
    #   "責務": {"test_illegal_position_keeps_previous": "合法でない手を含む position は無視され、標準エラーに理由が出ることを確かめる"},
    #   "処理": ["不正な手を含む position の後で go し、応答が有効な手であり、標準エラーに理由があることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_illegal_position_keeps_previous(self):
        torch.manual_seed(0)
        with tempfile.TemporaryDirectory() as tmp:
            bundle = Path(tmp) / "m.bundle"
            save_bundle(bundle, StudentNet(N_IN, POLICY_DIM, WIDTH, DEPTH), N_IN, POLICY_DIM, WIDTH, DEPTH)
            out, err = run_engine(bundle, ["usi", "position startpos moves 5e5d", "go nodes 1", "quit"])
        self.assertIn("illegal move", err)
        self.assertTrue(any(l.startswith("bestmove ") and l != "bestmove resign" for l in out))

    # {
    #   "責務": {"test_failed_position_keeps_state": "不正な手で失敗した position の後も、直前の局面と指し手の列が残ることを確かめる"},
    #   "処理": ["1 手だけの局面を作り、別の開始局面からの不正な列を送って False を確かめる", "moves と履歴が直前のまま、手番も変わらないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_failed_position_keeps_state(self):
        from yuna.usi_engine import YunaEngine

        torch.manual_seed(0)
        with tempfile.TemporaryDirectory() as tmp:
            bundle = Path(tmp) / "m.bundle"
            save_bundle(bundle, StudentNet(N_IN, POLICY_DIM, WIDTH, DEPTH), N_IN, POLICY_DIM, WIDTH, DEPTH)
            engine = YunaEngine(bundle)
        self.assertTrue(engine.set_position(["startpos", "moves", "7g7f"]))
        self.assertFalse(engine.set_position(["startpos", "moves", "7g7f", "9z9y"]))
        self.assertEqual(engine.moves, ["7g7f"])
        self.assertEqual(engine.board.turn, shogi.WHITE)
        self.assertEqual(len(engine.history), 1)

    # {
    #   "責務": {"test_bundle_format_rejected": "形式名が違う bundle が ValueError になることを確かめる"},
    #   "処理": ["別の形式名の辞書を保存し、load_bundle で例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_bundle_format_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.bundle"
            torch.save({"format": "other"}, path)
            with self.assertRaises(ValueError):
                load_bundle(path)


if __name__ == "__main__":
    unittest.main()
