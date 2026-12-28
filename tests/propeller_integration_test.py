"""山の上のプロペラスライム（Issue #399）の feature schema・推論接続・計測報告・大会・Dashboard の試験。"""

from __future__ import annotations

import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import torch  # noqa: E402

from learning_core import propeller_benchmark as bench  # noqa: E402
from learning_core.models import ModelSpec, build_model, propeller_spec  # noqa: E402
from learning_core.propeller_efficiency import count_parameters  # noqa: E402
from learning_core.propeller_features import encode_features, orient_square  # noqa: E402
from learning_core.propeller_inference import choose_pure_reference, choose_with_model  # noqa: E402
from learning_core.propeller_modes import FEATURE_CHANNELS, feature_shape  # noqa: E402
from learning_core.propeller_tournament import elo_from_score, match_spec, run_tournament  # noqa: E402

LEGAL = [3, 7, 11]


# {
#   "責務": {"_Fixed": "ロジットと価値が決まった値になる試験用モデル"},
#   "フィールド": {"weight": "device を持たせるための重み"}
# }
class _Fixed(torch.nn.Module):
    # {"責務": {"__init__": "重みを作る"}, "処理": ["1 要素の重みを持つ"], "引数": {}, "戻り値": []}
    def __init__(self) -> None:
        super().__init__()
        self.weight = torch.nn.Parameter(torch.zeros(1))

    # {"責務": {"forward": "索引 7 を最大、11 を次点にし、価値は入力の先頭にする"}, "処理": ["固定のロジットを作る"], "引数": {"x": "(1, N)"}, "戻り値": {"output": "(logits, value)"}}
    def forward(self, x):
        logits = torch.zeros(1, 20)
        logits[0, 7] = 3.0
        logits[0, 11] = 2.0
        return logits, x[:, 0]


# {
#   "責務": {"PropellerIntegrationTest": "接続部品を検査する"},
#   "処理": ["固定モデルと小さな構成で期待値を確かめる"],
#   "引数": {},
#   "戻り値": {"result": "unittest の結果"}
# }
class PropellerIntegrationTest(unittest.TestCase):
    # {"責務": {"test_features_are_side_relative": "手番の向きと面の並びを確かめる"}, "処理": ["先手番と後手番で鏡の局面が同じ入力になることを確かめる"], "引数": {}, "戻り値": []}
    def test_features_are_side_relative(self) -> None:
        black = encode_features({10: (0, 0)}, [[2, 0, 0, 0, 0, 0, 0], [0] * 7], 0)
        white = encode_features({70: (1, 0)}, [[0] * 7, [2, 0, 0, 0, 0, 0, 0]], 1)
        self.assertEqual(black, white)
        self.assertEqual(len(black), FEATURE_CHANNELS * 81)
        self.assertEqual(black[10], 1.0)
        self.assertEqual(black[28 * 81 + 5], 2.0)
        self.assertEqual(orient_square(0, 1), 80)
        with self.assertRaises(ValueError):
            encode_features({0: (0, 14)}, [[0] * 7, [0] * 7], 0)

    # {"責務": {"test_modes_use_model": "Raw は方策、Integrated と Full は外の値も使うことを確かめる"}, "処理": ["固定モデルで選ぶ"], "引数": {}, "戻り値": []}
    def test_modes_use_model(self) -> None:
        model = _Fixed()
        self.assertEqual(choose_with_model("raw", model, [0.0], LEGAL), 7)
        evaluator = {3: 1.0, 7: -1.0, 11: 0.0}
        self.assertEqual(choose_with_model("integrated", model, [0.0], LEGAL, evaluator), 3)
        self.assertEqual(choose_with_model("full", model, [0.0], LEGAL, evaluator, {3: -1.0, 7: -1.0, 11: 1.0}), 11)
        with self.assertRaises(ValueError):
            choose_with_model("integrated", model, [0.0], LEGAL)

    # {"責務": {"test_pure_efficientnet_references": "4 つの純粋参照の選び方を確かめる"}, "処理": ["子の価値と探索を注入する"], "引数": {}, "戻り値": []}
    def test_pure_efficientnet_references(self) -> None:
        model = _Fixed()
        child = lambda i: [{3: -0.9, 7: 0.9, 11: 0.0}[i]]  # noqa: E731
        self.assertEqual(choose_pure_reference("pure_efficientnet_policy_v1", model, [0.0], LEGAL), 7)
        self.assertEqual(choose_pure_reference("pure_efficientnet_value_v1", model, [0.0], LEGAL, child), 3)
        mixed = lambda i: [{3: -0.2, 7: 0.9, 11: -0.1}[i]]  # noqa: E731
        self.assertEqual(choose_pure_reference("pure_efficientnet_value_v1", model, [0.0], LEGAL, mixed), 3)
        self.assertEqual(choose_pure_reference("pure_efficientnet_policy_value_v1", model, [0.0], LEGAL, mixed), 11)
        seen = []

        # {"責務": {"search": "渡された手を記録して固定の点を返す"}, "処理": ["記録する"], "引数": {"top": "手の列"}, "戻り値": {"scores": "点"}}
        def search(top):
            seen.extend(top)
            return {7: 0.0, 11: 0.5}

        self.assertEqual(
            choose_pure_reference("pure_efficientnet_guided_search_v1", model, [0.0], LEGAL, search=search, top_k=2), 11
        )
        self.assertEqual(seen, [7, 11])
        with self.assertRaises(ValueError):
            choose_pure_reference("pure_efficientnet_value_v1", model, [0.0], LEGAL)

    # {"責務": {"test_sweep_and_report": "比較の組の数と、実モデルの小さな計測と報告を確かめる"}, "処理": ["全組を数える", "小さな構成を計測する", "Elo がある時だけ frontier ができることを確かめる"], "引数": {}, "戻り値": []}
    def test_sweep_and_report(self) -> None:
        self.assertEqual(len(bench.sweep_specs()), 3 * 2 * 3 * 3 * 2)
        rows = [
            bench.benchmark_spec("S", ModelSpec("mbconv", feature_shape(), 20, width=8, depth=1, block=b), "cpu", 0, 2)
            for b in ("mbconv", "fused_mbconv")
        ]
        self.assertIsNone(rows[0]["vram_mb"])
        self.assertEqual(bench.build_report(rows, "cpu")["frontier_ms"], [])
        name = bench.row_name(rows[0])
        report = bench.build_report(rows, "cpu", {name: 10.0})
        self.assertEqual(report["frontier_ms"], [name])
        node = shutil.which("node")
        if node is None:
            self.skipTest("node が無いため Dashboard の表の検査を省く（Issue #399）")
        with tempfile.TemporaryDirectory(dir=REPO_ROOT) as directory:
            path = Path(directory) / "report.json"
            path.write_text(json.dumps(report), encoding="utf-8")
            script = "const a=require(process.argv[1]);process.stdout.write(JSON.stringify(a.toTable(require(process.argv[2]))))"
            out = subprocess.run(
                [node, "-e", script, str(REPO_ROOT / "ui/propeller_dashboard/app.js"), str(path)],
                capture_output=True, text=True, check=True,
            )
        table = json.loads(out.stdout)
        self.assertEqual(len(table), 3)
        self.assertEqual(table[1][-1], "ms MACs")

    # {"責務": {"test_match_spec": "パラメータ数と時間で幅が合うことを確かめる"}, "処理": ["相手と同じ幅の構成が選ばれることを確かめる"], "引数": {}, "戻り値": []}
    def test_match_spec(self) -> None:
        spec = propeller_spec("S", (4, 9, 9), 20)
        small = ModelSpec("mbconv", (4, 9, 9), 20, width=48, depth=4)
        self.assertEqual(match_spec("matched_params", spec, small, (32, 48, 64)).width, 48)
        matched = match_spec("matched_latency", spec, small, (32, 48, 64), latency_of=lambda s: s.width * 1.0)
        self.assertEqual(matched.width, 48)
        opponent = ModelSpec("resnet", (4, 9, 9), 20, width=64, depth=4)
        chosen = match_spec("matched_params", spec, opponent, (32, 64, 96))
        gap = lambda w: abs(  # noqa: E731
            count_parameters(build_model(ModelSpec("mbconv", (4, 9, 9), 20, width=w, depth=4)))
            - count_parameters(build_model(opponent))
        )
        self.assertEqual(gap(chosen.width), min(gap(w) for w in (32, 64, 96)))
        with self.assertRaises(ValueError):
            match_spec("unknown", spec, small)

    # {"責務": {"test_tournament": "先後の入れ替えと集計を確かめる"}, "処理": ["偽の対局関数で実行する"], "引数": {}, "戻り値": []}
    def test_tournament(self) -> None:
        calls = []

        # {"責務": {"play": "先手なら勝ち、後手なら引き分けを返す"}, "処理": ["呼び出しを記録する"], "引数": {"args": "対局の条件"}, "戻り値": {"outcome": "結果"}}
        def play(*args):
            calls.append(args)
            return "win" if args[3] else "draw"

        result = run_tournament("matched_params", "propeller", ["crystal", "weed"], 2, play, seed=5)
        self.assertEqual(len(calls), 8)
        self.assertEqual((result["weed"]["wins"], result["weed"]["draws"]), (2, 2))
        self.assertAlmostEqual(result["crystal"]["elo"], 190.85, places=1)
        self.assertIsNone(elo_from_score(1, 0, 0))
        with self.assertRaises(ValueError):
            run_tournament("matched_params", "propeller", [], 1, play)


if __name__ == "__main__":
    unittest.main()
