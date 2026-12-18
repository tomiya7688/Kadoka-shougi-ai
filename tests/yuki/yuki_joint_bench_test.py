"""yuki_joint_bench.py の入力検査と、C++ の bench・evalbench・match（同一時間）との連携を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_features  # noqa: E402
import yuki_joint_bench  # noqa: E402
import yuki_nnue  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"


# {
#   "責務": {"write_net": "検査用の小さい重みを保存する"},
#   "処理": ["指定の幅で固定値の重みを作って保存する"],
#   "引数": {"path": "保存先", "hidden": "隠れ層の幅"},
#   "戻り値": {"none": "なし"}
# }
def write_net(path: Path, hidden: int) -> None:
    net = yuki_nnue.Network(
        feature_count=yuki_features.FEATURE_COUNT, hidden_size=hidden, qa=100,
        feature_weights=[[(f * 3 + j) % 9 - 4 for j in range(hidden)] for f in range(yuki_features.FEATURE_COUNT)],
        feature_bias=[50] * hidden, output_weights=[10 + j for j in range(hidden)], output_bias=0,
    )
    yuki_nnue.save_network(net, path)


class JointBenchTest(unittest.TestCase):
    def test_parse_nets_rejects_bad_input(self) -> None:
        with self.assertRaises(yuki_joint_bench.JointError):
            yuki_joint_bench.parse_nets(["a=x"])
        with self.assertRaises(yuki_joint_bench.JointError):
            yuki_joint_bench.parse_nets(["a=x", "a=y"])
        with self.assertRaises(yuki_joint_bench.JointError):
            yuki_joint_bench.parse_nets(["a", "b=y"])
        self.assertEqual([n for n, _ in yuki_joint_bench.parse_nets(["a=x", "b=y"])], ["a", "b"])

    def test_report_has_accuracy_speed_and_match(self) -> None:
        cli = os.environ.get("KADOKA_YUKI_CLI")
        if cli is None:
            # ctest（kadoka_yuki_joint_bench_test）が KADOKA_YUKI_CLI を渡して必ず実行する。
            self.skipTest("KADOKA_YUKI_CLI 未指定のため C++ との連携は ctest 側で確かめます")
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            write_net(base / "small.json", 4)
            write_net(base / "wide.json", 8)
            fixed = base / "fixed.jsonl"
            fixed.write_text(json.dumps({"id": "fixed-0001", "sfen": START, "features": yuki_features.collect_features(START), "label": 30}) + "\n", encoding="utf-8")
            out = base / "report.json"
            with contextlib.redirect_stdout(io.StringIO()):
                code = yuki_joint_bench.main(["--cli", cli, "--net", f"small={base / 'small.json'}", "--net", f"wide={base / 'wide.json'}", "--fixed", str(fixed),
                                              "--feature-count", str(yuki_features.FEATURE_COUNT), "--min-abs", "10", "--movetime-ms", "20", "--nodes", "200", "--jobs", "1", "--games", "2",
                                              "--max-plies", "12", "--out", str(out)])
            self.assertEqual(code, 0)
            report = json.loads(out.read_text(encoding="utf-8"))
            rows = {row["name"]: row for row in report["rows"]}
            self.assertEqual(set(rows), {"small", "wide"})
            self.assertIn("vs_base_score_rate", rows["wide"])
            self.assertNotIn("vs_base_score_rate", rows["small"])
            for row in rows.values():
                self.assertGreater(row["nps"], 0)
                self.assertGreaterEqual(row["mean_completed_depth"], 1)
                self.assertGreater(row["memory_bytes"], 0)
            self.assertLess(rows["small"]["memory_bytes"], rows["wide"]["memory_bytes"])
            # 出力先が既にあれば上書きしない。
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(yuki_joint_bench.main(["--cli", cli, "--net", "a=x", "--net", "b=y", "--fixed", str(fixed), "--feature-count", "1", "--min-abs", "1",
                                                        "--movetime-ms", "1", "--nodes", "1", "--games", "1", "--max-plies", "1", "--out", str(out)]), 3)


if __name__ == "__main__":
    unittest.main()
