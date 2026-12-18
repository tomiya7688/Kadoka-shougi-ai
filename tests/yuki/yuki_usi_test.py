"""kadoka_yuki_cli の usi モード（League の USI 対局から呼べること）を確かめる unittest。"""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_nnue  # noqa: E402
from yuki_features import FEATURE_COUNT  # noqa: E402


# {
#   "責務": {"write_weights": "検査用の小さい重みファイルを作る"},
#   "処理": ["hidden_size=4 の固定値の重みを保存する"],
#   "引数": {"folder": "保存先フォルダ"},
#   "戻り値": {"path": "重みファイルのパス"}
# }
def write_weights(folder: Path) -> Path:
    net = yuki_nnue.Network(
        feature_count=FEATURE_COUNT, hidden_size=4, qa=100,
        feature_weights=[[(f * 5 + j) % 11 - 5 for j in range(4)] for f in range(FEATURE_COUNT)],
        feature_bias=[50, 50, 50, 50], output_weights=[30, -20, 10, 5], output_bias=0,
    )
    path = folder / "network.json"
    yuki_nnue.save_network(net, path)
    return path


class UsiTest(unittest.TestCase):
    def setUp(self) -> None:
        self.cli = os.environ.get("KADOKA_YUKI_CLI")
        if self.cli is None:
            # ctest（kadoka_yuki_usi_test）が KADOKA_YUKI_CLI を渡して必ず実行する。
            self.skipTest("KADOKA_YUKI_CLI 未指定のため usi モードは ctest 側で確かめます")

    def test_go_movetime_returns_legal_bestmove(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            weights = write_weights(Path(folder))
            script = "usi\nisready\nusinewgame\nposition startpos moves 7g7f 3c3d\ngo movetime 200\n"
            proc = subprocess.Popen([self.cli, "usi", "--weights", str(weights)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert proc.stdin is not None and proc.stdout is not None
            proc.stdin.write(script)
            proc.stdin.flush()
            lines = []
            start = time.time()
            while time.time() - start < 5:
                line = proc.stdout.readline()
                lines.append(line.strip())
                if line.startswith("bestmove"):
                    break
            proc.stdin.write("quit\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
            self.assertIn("usiok", lines)
            self.assertIn("readyok", lines)
            best = [l for l in lines if l.startswith("bestmove")]
            self.assertEqual(len(best), 1)
            self.assertNotEqual(best[0], "bestmove resign")

    def test_stop_cancels_a_long_search(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            weights = write_weights(Path(folder))
            proc = subprocess.Popen([self.cli, "usi", "--weights", str(weights)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert proc.stdin is not None and proc.stdout is not None
            proc.stdin.write("position startpos\ngo infinite\n")
            proc.stdin.flush()
            time.sleep(0.3)
            began = time.time()
            proc.stdin.write("stop\n")
            proc.stdin.flush()
            best = None
            while time.time() - began < 3:
                line = proc.stdout.readline()
                if line.startswith("bestmove"):
                    best = line.strip()
                    break
            proc.stdin.write("quit\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
            self.assertIsNotNone(best)
            self.assertLess(time.time() - began, 1.5)


if __name__ == "__main__":
    unittest.main()
