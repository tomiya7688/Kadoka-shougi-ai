"""学習器（learning_core の residual_mlp）の出力と、C++ の Student 推論の出力が一致することを確かめる。Issue #313、#428。

引数1: kadoka_student_eval の実行ファイルのパス。
"""

from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "expert_iteration"))

EVAL_BIN = ""
IN_DIM = 176
POLICY_DIM = 81


class StudentNetCrosscheckTest(unittest.TestCase):
    # {
    #   "責務": "学習器のモデルと C++ 推論の、方策 logits と価値が1e-4以内で一致することを確かめる",
    #   "処理": ["1: 乱数で初期化したモデルを作る", "2: 重みを書き出して C++ に入力を渡す", "3: torch の出力と比べる"],
    #   "引数": {},
    #   "戻り値": "なし"
    # }
    def test_cpp_forward_matches_learning_core(self) -> None:
        import torch
        from learning_core.models import ModelSpec, build_model
        from export_student_net import export_state

        torch.manual_seed(0)
        spec = ModelSpec("residual_mlp", (1, 1, IN_DIM), POLICY_DIM, 8, 2, 4)
        model = build_model(spec).eval()
        rng = np.random.default_rng(1)
        features = (rng.random(IN_DIM) < 0.2).astype(np.float32)
        with tempfile.TemporaryDirectory() as tmp:
            weights = Path(tmp) / "net.txt"
            export_state(model.state_dict(), weights, IN_DIM, POLICY_DIM)
            proc = subprocess.run(
                [EVAL_BIN, str(weights)],
                input=" ".join(f"{v:.9g}" for v in features), capture_output=True, text=True, check=True,
            )
        lines = proc.stdout.splitlines()
        cpp_value = float(lines[0].split()[1])
        cpp_logits = np.array([float(line.split()[2]) for line in lines[1:]], dtype=np.float32)
        with torch.no_grad():
            logits, value = model(torch.from_numpy(features).reshape(1, -1))
        self.assertEqual(cpp_logits.shape[0], POLICY_DIM)
        self.assertGreater(float(np.max(np.abs(cpp_logits))), 1e-3, "output must not be trivially zero")
        self.assertLess(float(np.max(np.abs(cpp_logits - logits[0].numpy()))), 1e-4)
        self.assertLess(abs(cpp_value - float(value[0])), 1e-4)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: student_net_crosscheck_test.py <kadoka_student_eval>", file=sys.stderr)
        sys.exit(2)
    EVAL_BIN = sys.argv[1]
    unittest.main(argv=[sys.argv[0]])
