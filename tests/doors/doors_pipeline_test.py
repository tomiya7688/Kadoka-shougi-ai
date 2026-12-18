"""Doorsへようこそ（#320）の検査: 符号化、行動の復号、データ作成、学習、直接方策、固定予算探索、対局。

実行: python3 tests/doors/doors_pipeline_test.py <kadoka_doors_tool の実行ファイル>
GPU は使わない（CPU 版 torch）。GPU の検査は別途行い、未確認の間は GPU 未確認と書く。
"""

from __future__ import annotations

import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "doors" / "py"))
sys.path.insert(0, str(REPO_ROOT / "tools"))

TOOL = sys.argv[1] if len(sys.argv) > 1 else ""
if TOOL:
    sys.argv = sys.argv[:1]

from doors_ai import core  # noqa: E402
from doors_ai.play import START_SFEN, direct_player, match, random_player, search_player  # noqa: E402


# {
#   "責務": {"start_record": "平手の初形を C++ ツールで符号化した局面レコードを得る"},
#   "処理": ["DoorsTool を開き、初形の SFEN を符号化する", "ツールを閉じる"],
#   "引数": {"tool": "kadoka_doors_tool の実行ファイル"},
#   "戻り値": {"record": "局面レコード"},
#   "副作用": {"プロセス": "doors_tool を一時的に起動する"}
# }
def start_record(tool: str) -> dict:
    proc = core.DoorsTool(tool)
    try:
        return proc.encode(START_SFEN)
    finally:
        proc.close()


class EncodingTest(unittest.TestCase):
    # {
    #   "責務": {"test_planes_are_one_hot_board": "盤の各マスに駒の面が 1 つだけ立つことを確かめる"},
    #   "処理": ["初形のレコードを平面にする", "各マスの駒の面の和が 1 であることを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": "なし"
    # }
    def test_planes_are_one_hot_board(self):
        record = {"board": [0] * 81, "hand": [0] * 14, "side": 0}
        record["board"][44] = 8
        x = core.encode_planes(record).reshape(core.PLANES, 81)
        self.assertEqual(x.shape, (core.PLANES, 81))
        self.assertEqual(float(x[8, 44]), 1.0)
        self.assertEqual(float(x[:core.PIECE_TOKENS, :].sum(axis=0).max()), 1.0)

    # {
    #   "責務": {"test_hand_and_side_planes": "持駒の枚数と手番が面に正しく入ることを確かめる"},
    #   "処理": ["先手の歩 2 枚、後手の金 1 枚の局面を平面にする", "持駒と手番の面の値を確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": "なし"
    # }
    def test_hand_and_side_planes(self):
        record = {"board": [0] * 81, "hand": [0] * 14, "side": 1}
        record["hand"][0] = 2
        record["hand"][7 + 4] = 1
        x = core.encode_planes(record).reshape(core.PLANES, 81)
        self.assertAlmostEqual(float(x[core.PIECE_TOKENS + 0, 0]), 2 / core.HAND_SCALE)
        self.assertAlmostEqual(float(x[core.PIECE_TOKENS + 7 + 4, 80]), 1 / core.HAND_SCALE)
        self.assertEqual(float(x[core.PLANES - 1, 0]), 1.0)

    # {
    #   "責務": {"test_decode_is_inverse_of_legal_indices": "合法手の番号が復号で範囲内の移動になることを確かめる"},
    #   "処理": ["初形の合法手番号を復号する", "移動元・移動先・持駒の並びが範囲内であることを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": "なし"
    # }
    def test_decode_is_inverse_of_legal_indices(self):
        if not TOOL:
            self.skipTest("doors_tool のパスが無い")
        record = start_record(TOOL)
        self.assertEqual(len(record["legal"]), 30)
        for index in record["legal"]:
            action = core.decode_action(index)
            self.assertEqual(action["kind"], "board")
            self.assertTrue(0 <= action["from"] < 81 and 0 <= action["to"] < 81)
        self.assertEqual(core.decode_action(core.POLICY_DIM - 1)["kind"], "drop")
        with self.assertRaises(ValueError):
            core.decode_action(core.POLICY_DIM)


class SelfplayTest(unittest.TestCase):
    # {
    #   "責務": {"test_selfplay_records_are_consistent": "自己対局の行が合法手を含み、勝敗が -1、0、+1 のどれかであることを確かめる"},
    #   "処理": ["ツールで 3 局の自己対局を作る", "選んだ手が合法手に含まれることを確かめる", "z の値の範囲を確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "doors_tool を 1 回起動する"}
    # }
    def test_selfplay_records_are_consistent(self):
        if not TOOL:
            self.skipTest("doors_tool のパスが無い")
        records = core.selfplay_records(TOOL, 3, 7, 60)
        self.assertGreater(len(records), 0)
        for r in records:
            self.assertIn(r["chosen"], r["legal"])
            self.assertIn(r["z"], (-1, 0, 1))


class TrainingPipelineTest(unittest.TestCase):
    # {
    #   "責務": {"test_train_and_act": "データ作成、1 エポックの学習、直接方策、固定予算探索が合法手を返すことを確かめる"},
    #   "処理": [
    #     "自己対局から学習と検証のシャードを作る",
    #     "tiny の residual_mlp を 1 エポック学習する（CPU）",
    #     "直接方策の手が合法手であることを確かめる",
    #     "固定予算探索の手が合法手で、評価数が予算以下であることを確かめる"
    #   ],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": {"ファイルシステム": "一時ディレクトリに学習結果を書く"}
    # }
    def test_train_and_act(self):
        if not TOOL:
            self.skipTest("doors_tool のパスが無い")
        try:
            import torch  # noqa: F401
        except ImportError:
            self.skipTest("torch が未導入（install_backend.sh で導入）")
        from doors_ai.train import build_dataset, train_run

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            records = core.selfplay_records(TOOL, 8, 11, 80)
            dataset = build_dataset(records, tmp_path / "data")
            self.assertGreater(dataset["rows_train"], 0)
            run = train_run("residual_mlp", "tiny", tmp_path / "data", tmp_path / "run", 1, 5, "cpu")
            self.assertTrue(run["completed"])
            self.assertFalse(run["gpu_checked"])

            handle = core.load_model(tmp_path / "run", device="cpu")
            record = start_record(TOOL)
            index = core.direct_policy_move(handle, record)
            self.assertIn(index, record["legal"])
            chosen, nodes = core.fixed_budget_search_move(handle, record, 4)
            self.assertIn(chosen, record["legal"])
            self.assertLessEqual(nodes, 5)

            proc = core.DoorsTool(TOOL)
            try:
                summary = match(proc, direct_player(handle), random_player(), 2, 3, 40)
                self.assertEqual(summary["games"], 2)
                self.assertEqual(summary["wins"] + summary["draws"] + summary["losses"], 2)
                summary2 = match(proc, search_player(handle, 4), random_player(), 2, 3, 40)
                self.assertEqual(summary2["games"], 2)
            finally:
                proc.close()


class ManifestTest(unittest.TestCase):
    # {
    #   "責務": {"test_manifest_lists_pure_ids": "manifest に Pure 2 件の ID と Issue 番号が入っていることを確かめる"},
    #   "処理": ["manifest の JSON を読む", "ID と Issue 番号を確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": [],
    #   "副作用": "なし"
    # }
    def test_manifest_lists_pure_ids(self):
        path = REPO_ROOT / "tools" / "doors" / "manifest" / "doors_welcome_v1.json"
        data = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(data["issue"], 320)
        ids = {item["id"] for item in data["pure_technique_ids"]}
        self.assertEqual(ids, {"pure_end_to_end_policy_value_v1", "pure_giant_neural_evaluator_v1"})
        self.assertEqual(data["action_space"]["policy_dim"], core.POLICY_DIM)


if __name__ == "__main__":
    unittest.main(verbosity=1)
