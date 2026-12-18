"""Student を読み込んだ USI エンジン（StudentFile）の検査。Issue #313。

引数1: kadoka_usi_engine の実行ファイルのパス。
学習器のモデルから重みを書き出し、StudentFile で読ませて go nodes で手を返すことを確かめる。
存在しない重みを指定した時はエラーを返し、探索は既定の評価のまま動くことも確かめる。
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "expert_iteration"))

ENGINE_BIN = ""
IN_DIM = 176
POLICY_DIM = 81


# {
#   "責務": "USI エンジンを1回起動し、与えた命令列の出力を返す",
#   "処理": ["1: 命令を改行で連結して標準入力に流す", "2: 終了まで待つ", "3: 標準出力を返す"],
#   "引数": {"commands": "USI の命令の列"},
#   "戻り値": "標準出力の文字列"
# }
def run_engine(commands):
    proc = subprocess.run([ENGINE_BIN], input="\n".join(commands) + "\n", capture_output=True, text=True, timeout=300)
    return proc.stdout


class StudentEngineTest(unittest.TestCase):
    # {
    #   "責務": "StudentFile で読んだ Student が go nodes で合法な手を返すことを確かめる",
    #   "処理": ["1: 乱数初期化の残差 MLP から重みを書き出す", "2: StudentFile を設定して go nodes 300 を送る", "3: bestmove の手が返り、読み込みエラーが無いことを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": "なし"
    # }
    def test_student_engine_returns_bestmove(self) -> None:
        import torch
        from learning_core.models import ModelSpec, build_model
        from export_student_net import export_state

        torch.manual_seed(0)
        model = build_model(ModelSpec("residual_mlp", (1, 1, IN_DIM), POLICY_DIM, 8, 2, 4)).eval()
        with tempfile.TemporaryDirectory() as tmp:
            weights = Path(tmp) / "student.txt"
            export_state(model.state_dict(), weights, IN_DIM, POLICY_DIM)
            out = run_engine(["usi", f"setoption name StudentFile value {weights}", "isready",
                              "position startpos", "go nodes 300", "quit"])
        self.assertNotIn("StudentFile error", out)
        best = [line for line in out.splitlines() if line.startswith("bestmove ")]
        self.assertEqual(len(best), 1)
        move = best[0].split()[1]
        self.assertNotEqual(move, "resign")
        self.assertGreaterEqual(len(move), 4)

    # {
    #   "責務": "存在しない重みを指定すると、エラーを返し、既定の評価で探索できることを確かめる",
    #   "処理": ["1: 存在しないパスで StudentFile を設定する", "2: エラーの info string があることを確かめる", "3: 続けて go nodes で bestmove が返ることを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": "なし"
    # }
    def test_missing_student_file_reports_error_and_keeps_engine(self) -> None:
        out = run_engine(["usi", "setoption name StudentFile value /nonexistent/student.txt", "isready",
                          "position startpos", "go nodes 300", "quit"])
        self.assertIn("info string StudentFile error", out)
        self.assertTrue(any(line.startswith("bestmove ") for line in out.splitlines()))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: student_engine_test.py <kadoka_usi_engine>", file=sys.stderr)
        sys.exit(2)
    ENGINE_BIN = sys.argv[1]
    sys.argv = sys.argv[:1]
    unittest.main(verbosity=2)
