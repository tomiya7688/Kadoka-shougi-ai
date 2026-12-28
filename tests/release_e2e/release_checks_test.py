#!/usr/bin/env python3
"""release_checks.py の合否判定を、ビルド成果物なしで確かめる（#104）。"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CHECKS = os.path.join(ROOT, "tools", "release_e2e", "release_checks.py")
START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"


# {
#   "責務": "run: release_checks.py を実行して終了コードを返す",
#   "引数": {"args": "サブコマンドと引数"},
#   "戻り値": "終了コード"
# }
def run(*args):
    return subprocess.run([sys.executable, "-B", CHECKS, *args], capture_output=True, timeout=120).returncode


# {
#   "責務": "ReleaseChecksTest: 履歴の整合性と仮対戦の失敗の判定を確かめる（#104）"
# }
class ReleaseChecksTest(unittest.TestCase):
    # {
    #   "責務": "setUp: テストごとの作業場所を作り、終了時に消す"
    # }
    def setUp(self):
        self.work = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.work)

    # {
    #   "責務": "history: 2 行の履歴を書いて検査の終了コードを返す",
    #   "引数": {"last": "終局局面の行で上書きする項目"},
    #   "戻り値": "終了コード"
    # }
    def history(self, **last):
        first = {"schema": "kadoka.board_state", "version": 1, "game_id": "g", "ply": 0, "sfen": START, "side_to_move": "black"}
        second = dict(first, ply=1, sfen=START.replace(" b ", " w "), side_to_move="white")
        second.update(last)
        path = os.path.join(self.work, "history.jsonl")
        with open(path, "w", encoding="utf-8") as f:
            f.write(json.dumps(first) + "\n" + json.dumps(second) + "\n")
        return run("history", path)

    # {
    #   "責務": "test_history: 整合する履歴だけが合格する"
    # }
    def test_history(self):
        self.assertEqual(self.history(), 0)
        self.assertEqual(self.history(game_id="other"), 1)
        self.assertEqual(self.history(ply=2), 1)
        self.assertEqual(self.history(version=2), 1)
        self.assertEqual(run("history", os.path.join(self.work, "missing")), 1)

    # {
    #   "責務": "test_match_failures: エンジンが無い場合と、終了するだけのエンジンの場合は不合格になる"
    # }
    @unittest.skipIf(os.name == "nt", "実行権限つきのスクリプトを使うため")
    def test_match_failures(self):
        stage = os.path.join(self.work, "stage")
        self.assertEqual(run("match", stage, os.path.join(self.work, "a")), 1)
        os.makedirs(os.path.join(stage, "bin"))
        engine = os.path.join(stage, "bin", "kadoka_usi_engine")
        with open(engine, "w", encoding="utf-8") as f:
            f.write("#!/bin/sh\nexit 0\n")
        os.chmod(engine, 0o755)
        self.assertEqual(run("match", stage, os.path.join(self.work, "b")), 1)

    # {
    #   "責務": "test_usage: 使い方の誤りは終了コード 2 になる"
    # }
    def test_usage(self):
        self.assertEqual(run("match"), 2)


if __name__ == "__main__":
    unittest.main()
