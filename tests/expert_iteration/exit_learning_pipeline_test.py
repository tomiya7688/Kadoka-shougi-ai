"""Expert Iteration のパイプライン検査（ゲート CLI → npz 変換 → learning_core の学習）。Issue #313、#428。

引数1: kadoka_exit_gate の実行ファイルのパス。
"""

from __future__ import annotations

import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "expert_iteration"))

import exit_learning  # noqa: E402

GATE_BIN = ""
FEATURE_DIM = 3
POLICY_SIZE = 4


# {
#   "責務": "float を C++ の encode_teacher_response と同じ16進8桁にする",
#   "引数": {"value": "float"},
#   "戻り値": "16進8桁"
# }
def float_hex(value: float) -> str:
    return "%08x" % struct.unpack("<I", struct.pack("<f", value))[0]


# {
#   "責務": "C++ の encode_teacher_response と同じ形式の応答ブロックを1件作る",
#   "引数": {"index": "番号", "member": "個体ID", "league": "リーグID", "teacher": "教師ID", "depth": "深さ"},
#   "戻り値": "ブロックの文字列"
# }
def block(index: int, member: str = "member_a", league: str = "own_league",
          teacher: str = "alpha_beta_depth", depth: int = 8) -> str:
    feats = [((index * 7 + k * 3) % 11) / 10.0 - 0.5 for k in range(FEATURE_DIM)]
    action = index % POLICY_SIZE
    lines = [
        HEADER,
        f"position\tpos{index}",
        f"league\t{league}",
        f"participant\t{member}",
        "features\t" + "\t".join(float_hex(f) for f in feats),
        "value\t0.25",
        "result\t-",
        f"teacher\t{teacher}\tv1\tcfg\t{depth}\t1000\t20\t1\t0\t0",
        f"cand\t{action}\t7g7f\t3\t0.2",
        f"cand\t{(action + 1) % POLICY_SIZE}\t2g2f\t1\t-0.1",
    ]
    return "\n".join(lines) + "\n"


HEADER = "KADOKA_EXIT_RESPONSE_V1"


class ExitLearningPipelineTest(unittest.TestCase):
    # {
    #   "責務": "ゲート CLI が名簿外と校正外を拒否し、通ったものだけを学習器へ渡せることを確認する",
    #   "処理": ["1: 通すブロックと拒否するブロックを混ぜて入力する", "2: 出力のブロック数を数える", "3: 通過分を npz に変換して学習する"],
    #   "引数": {},
    #   "戻り値": "なし"
    # }
    def test_gate_export_and_learning_core_training(self) -> None:
        self.assertTrue(GATE_BIN, "gate binary path is required")
        good = [block(i) for i in range(40)]
        foreign = [block(100, member="outsider"), block(101, league="other_league")]
        uncal = [block(102, teacher="uncalibrated")]
        shallow = [block(103, depth=1)]
        stdin = "".join(good + foreign + uncal + shallow)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gated = subprocess.run(
                [GATE_BIN, "own_league", "member_a", "alpha_beta_depth=1.0", str(FEATURE_DIM), str(POLICY_SIZE)],
                input=stdin, capture_output=True, text=True, check=True,
            )
            self.assertIn("accepted=", gated.stderr)
            self.assertIn("reject foreign_league=1", gated.stderr)
            self.assertIn("reject foreign_participant=1", gated.stderr)
            self.assertIn("reject uncalibrated_teacher=1", gated.stderr)
            # shallow（深さ1）は重み 1/8 で、既定の下限 0.05 を超えるため通る
            accepted_count = gated.stdout.count(HEADER)
            self.assertEqual(accepted_count, 41)

            gated_path = root / "gated.txt"
            gated_path.write_text(gated.stdout, encoding="utf-8")
            light_dir = root / "light"
            official_dir = root / "official"
            samples, shards = exit_learning.export(str(gated_path), light_dir, POLICY_SIZE, FEATURE_DIM, 16)
            self.assertEqual(samples, accepted_count)
            self.assertEqual(shards, 3)
            with np.load(sorted(light_dir.glob("*.npz"))[0]) as data:
                self.assertEqual(data["x"].shape[1], FEATURE_DIM)
                self.assertEqual(data["pi"].shape[1], POLICY_SIZE)
                self.assertTrue(np.allclose(data["pi"].sum(axis=1), 1.0, atol=1e-5))

            # 公式リーグ由来は別のディレクトリに置く（出所の区別）
            exit_learning.export(str(gated_path), official_dir, POLICY_SIZE, FEATURE_DIM, 64)
            result = root / "result.json"
            code = exit_learning.train([
                "--light-dir", str(light_dir), "--official-dir", str(official_dir),
                "--kind", "residual_mlp", "--in-shape", "1", "1", str(FEATURE_DIM),
                "--policy-dim", str(POLICY_SIZE), "--seed", "1", "--light-epochs", "1",
                "--official-epochs", "1", "--light-replay-ratio", "0.5", "--device", "cpu",
                "--result", str(result), "--ckpt-dir", str(root / "ckpt"), "--work-dir", str(root / "work"),
            ])
            self.assertEqual(code, 0)
            data = json.loads(result.read_text(encoding="utf-8"))
            self.assertTrue(data, "learning_core must write a non-empty result")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: exit_learning_pipeline_test.py <kadoka_exit_gate>", file=sys.stderr)
        sys.exit(2)
    GATE_BIN = sys.argv[1]
    unittest.main(argv=[sys.argv[0]])
