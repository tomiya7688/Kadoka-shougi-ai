"""yuki_nnue.py の整数 NNUE 評価・差分更新・重みファイルの検査を確かめる unittest。"""

from __future__ import annotations

import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

# tools/yuki を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_nnue  # noqa: E402
from yuki_nnue import Accumulator, Network, NnueError  # noqa: E402


# {
#   "責務": {"small_network": "手計算できる小さい重みの Network を作る"},
#   "処理": ["F=3、H=2、qa=10 の固定値を入れる"],
#   "引数": {"qa": "clipped ReLU の上限"},
#   "戻り値": {"network": "テスト用の Network"}
# }
def small_network(qa: int = 10) -> Network:
    return Network(
        feature_count=3,
        hidden_size=2,
        qa=qa,
        feature_weights=[[1, 2], [3, -4], [5, 6]],
        feature_bias=[1, 1],
        output_weights=[1, 1],
        output_bias=0,
    )


class NnueEvaluateTest(unittest.TestCase):
    # {
    #   "責務": {"test_hand_computed_value": "手計算の評価値と一致することを確かめる"},
    #   "処理": ["特徴 0 と 2 を有効にして評価する", "期待値 16 と比べる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_hand_computed_value(self) -> None:
        self.assertEqual(small_network().evaluate_features([0, 2]), 16)

    # {
    #   "責務": {"test_clipped_relu_upper_and_lower": "clipped ReLU の上限と下限（0）が効くことを確かめる"},
    #   "処理": ["qa=5 で上限に切り詰める", "負の隠れ値が 0 になることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_clipped_relu_upper_and_lower(self) -> None:
        self.assertEqual(small_network(qa=5).evaluate_features([0, 2]), 10)
        # 特徴 1 だけでは [4, -3] になり、負の値は 0 に切り詰められて 4 になる。
        self.assertEqual(small_network().evaluate_features([1]), 4)

    # {
    #   "責務": {"test_empty_features_is_bias_only": "特徴が無い時は隠れ層がバイアスだけになることを確かめる"},
    #   "処理": ["特徴の無い評価値を計算する", "バイアス由来の値 2 と比べる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_empty_features_is_bias_only(self) -> None:
        self.assertEqual(small_network().evaluate_features([]), 2)


class IncrementalUpdateTest(unittest.TestCase):
    # {
    #   "責務": {"test_random_add_remove_matches_refresh": "差分更新の結果が全再計算と常に一致することを確かめる"},
    #   "処理": ["乱数の seed を固定して add と remove を繰り返す", "毎回 refresh の結果と比べる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_random_add_remove_matches_refresh(self) -> None:
        rng = random.Random(7)
        net = Network(
            feature_count=40,
            hidden_size=16,
            qa=127,
            feature_weights=[[rng.randint(-300, 300) for _ in range(16)] for _ in range(40)],
            feature_bias=[rng.randint(-50, 50) for _ in range(16)],
            output_weights=[rng.randint(-20, 20) for _ in range(16)],
            output_bias=3,
        )
        acc = Accumulator(net)
        for _ in range(300):
            feature = rng.randrange(40)
            if feature in acc.active_features():
                acc.remove(feature)
            else:
                acc.add(feature)
            oracle = Accumulator(net)
            oracle.refresh(acc.active_features())
            self.assertEqual(acc.evaluate(), oracle.evaluate())
            self.assertEqual(acc.active_features(), oracle.active_features())

    # {
    #   "責務": {"test_invalid_operations_are_rejected": "範囲外・重複・未有効の操作を拒否することを確かめる"},
    #   "処理": ["範囲外の追加、二重追加、未有効の削除、重複のある refresh を試す"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_invalid_operations_are_rejected(self) -> None:
        acc = Accumulator(small_network())
        with self.assertRaises(NnueError):
            acc.add(3)
        with self.assertRaises(NnueError):
            acc.add(True)
        acc.add(0)
        with self.assertRaises(NnueError):
            acc.add(0)
        with self.assertRaises(NnueError):
            acc.remove(1)
        with self.assertRaises(NnueError):
            acc.refresh([1, 1])


class NetworkFileTest(unittest.TestCase):
    # {
    #   "責務": {"test_save_load_roundtrip": "保存して読み直した重みが同じ評価値を返すことを確かめる"},
    #   "処理": ["一時フォルダへ保存する", "読み直して評価値を比べる", "上書きを拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_save_load_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "w.json"
            net = small_network()
            yuki_nnue.save_network(net, path)
            loaded = yuki_nnue.load_network(path)
            self.assertEqual(loaded.evaluate_features([0, 2]), 16)
            with self.assertRaises(NnueError):
                yuki_nnue.save_network(net, path)

    # {
    #   "責務": {"test_rejects_bad_files": "形式・長さ・範囲・型の不備を拒否することを確かめる"},
    #   "処理": ["format 違い、項目不足、長さ違い、int16 範囲外、bool を試す"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_rejects_bad_files(self) -> None:
        base = yuki_nnue.network_to_dict(small_network())
        cases = {
            "format": {**base, "format": "other"},
            "missing": {k: v for k, v in base.items() if k != "qa"},
            "row_length": {**base, "feature_weights": [[1], [3, -4], [5, 6]]},
            "range": {**base, "output_weights": [40000, 1]},
            "bool": {**base, "feature_bias": [True, 1]},
            "qa": {**base, "qa": 0},
        }
        with tempfile.TemporaryDirectory() as tmp:
            for name, data in cases.items():
                with self.subTest(name=name):
                    path = Path(tmp) / f"{name}.json"
                    path.write_text(json.dumps(data), encoding="utf-8")
                    with self.assertRaises(NnueError):
                        yuki_nnue.load_network(path)

    # {
    #   "責務": {"test_parameter_count": "パラメータ数が F*H + 2H + 1 と一致することを確かめる"},
    #   "処理": ["小さい Network のパラメータ数を求める", "期待値 13 と比べる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_parameter_count(self) -> None:
        self.assertEqual(small_network().parameter_count(), 3 * 2 + 2 * 2 + 1)


if __name__ == "__main__":
    unittest.main()
