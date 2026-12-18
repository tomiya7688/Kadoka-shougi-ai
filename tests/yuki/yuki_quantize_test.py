"""yuki_quantize.py の教師混合・整数化・量子化誤差を確かめる unittest。"""

from __future__ import annotations

import random
import sys
import unittest
from fractions import Fraction
from pathlib import Path

# tools/yuki を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_quantize as q  # noqa: E402
from yuki_nnue import INT16_MAX  # noqa: E402


# {
#   "責務": {"random_float_net": "乱数で浮動小数の NNUE を作る（テスト用）"},
#   "処理": ["seed から重みを作る", "feature_count・hidden の形で FloatNet を返す"],
#   "引数": {"seed": "乱数の seed", "feature_count": "特徴数", "hidden": "隠れ層の幅", "qa": "量子化の倍率"},
#   "戻り値": {"net": "FloatNet"}
# }
def random_float_net(seed: int, feature_count: int, hidden: int, qa: int) -> q.FloatNet:
    rng = random.Random(seed)
    return q.FloatNet(
        feature_count=feature_count,
        hidden_size=hidden,
        feature_weights=[[rng.uniform(-0.3, 0.3) for _ in range(hidden)] for _ in range(feature_count)],
        hidden_bias=[rng.uniform(-0.1, 0.1) for _ in range(hidden)],
        output_weights=[rng.uniform(-80, 80) for _ in range(hidden)],
        output_bias=rng.uniform(-20, 20),
        qa=qa,
    )


class RoundHalfAwayTest(unittest.TestCase):
    # {
    #   "責務": {"test_rounds_away_from_zero": "四捨五入が 0 から遠ざかる側に半分を丸めることを確かめる"},
    #   "処理": ["2.5 と -2.5 と 2.4 を丸める"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_rounds_away_from_zero(self) -> None:
        self.assertEqual(q.round_half_away(Fraction(5, 2)), 3)
        self.assertEqual(q.round_half_away(Fraction(-5, 2)), -3)
        self.assertEqual(q.round_half_away(Fraction(12, 5)), 2)
        self.assertEqual(q.round_half_away(Fraction(-12, 5)), -2)


class MixTest(unittest.TestCase):
    # {
    #   "責務": {"test_parse_mix_accepts_valid_and_rejects_bad": "教師混合の指定の受理と拒否を確かめる"},
    #   "処理": ["正しい指定を読む", "未知の名前、重複、範囲外、形式違いを拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_parse_mix_accepts_valid_and_rejects_bad(self) -> None:
        self.assertEqual(q.parse_mix("search_result=6,game_result=2"), {"search_result": 6, "game_result": 2})
        for bad in ("unknown=1", "search_result=0", "search_result=1001", "search_result", "search_result=1,search_result=2", "search_result=x"):
            with self.assertRaises(q.MixError, msg=bad):
                q.parse_mix(bad)

    # {
    #   "責務": {"test_mix_target_is_rounded_weighted_mean": "重み付き平均が有理数で四捨五入されることを確かめる"},
    #   "処理": ["(6*10 + 2*3)/8 = 7.75 を 8 にする", "欠けた教師で拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_mix_target_is_rounded_weighted_mean(self) -> None:
        self.assertEqual(q.mix_target({"search_result": 10, "game_result": 3}, {"search_result": 6, "game_result": 2}), 8)
        with self.assertRaises(q.MixError):
            q.mix_target({"search_result": 10}, {"search_result": 6, "game_result": 2})


class QuantizeTest(unittest.TestCase):
    # {
    #   "責務": {"test_quantize_int_rejects_out_of_range": "範囲外の量子化を黙って切り詰めず、例外にすることを確かめる"},
    #   "処理": ["範囲内の値を量子化する", "範囲外と無限大を拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_quantize_int_rejects_out_of_range(self) -> None:
        self.assertEqual(q.quantize_int(1.5, 10, -100, 100, "x"), 15)
        with self.assertRaises(q.MixError):
            q.quantize_int(1000.0, 100, -INT16_MAX, INT16_MAX, "x")
        with self.assertRaises(q.MixError):
            q.quantize_int(float("inf"), 1, -10, 10, "x")

    # {
    #   "責務": {"test_quantization_error_within_bound": "量子化の誤差が理論上の上限以内に収まることを確かめる"},
    #   "処理": ["乱数の浮動小数 NNUE を量子化する", "局面の誤差の最大を求める", "特徴数に応じた上限と比べる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_quantization_error_within_bound(self) -> None:
        qa = 127
        net = random_float_net(3, feature_count=12, hidden=6, qa=qa)
        network = q.quantize_network(net)
        samples = [[0, 2, 5], [1], [3, 4, 6, 7, 8], [], [9, 10, 11]]
        error = q.quantization_error(net, network, samples)
        # 隠れ層の値の丸め誤差は 0.5(k+1)/qa（k は有効な特徴数、+1 はバイアス）。
        # 出力重みの丸め誤差は 0.5 で、隠れ層の値は 0〜1 なので、それぞれの寄与は 0.5 を超えない。
        # 出力バイアスの丸めは 0.5/qa。切り詰めは 1 に対して 1 倍なので誤差を増やさない。
        bound = 0.0
        for features in samples:
            k = len(features)
            hidden_error = sum(abs(o) * 0.5 * (k + 1) / qa for o in net.output_weights)
            bound = max(bound, hidden_error + 0.5 * len(net.output_weights) + 0.5 / qa)
        self.assertLessEqual(error["max_abs"], bound)
        self.assertGreaterEqual(error["mean_abs"], 0.0)

    # {
    #   "責務": {"test_quantize_network_keeps_shape_and_scale": "量子化した Network の形と評価値の単位（score / qa が cp）を確かめる"},
    #   "処理": ["量子化する", "形と qa を比べる", "score / qa が予測と近いことを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_quantize_network_keeps_shape_and_scale(self) -> None:
        net = random_float_net(5, feature_count=4, hidden=3, qa=50)
        network = q.quantize_network(net)
        self.assertEqual(network.feature_count, 4)
        self.assertEqual(network.hidden_size, 3)
        self.assertEqual(network.qa, 50)
        # 許容差は前のテストと同じ理論上の上限（有効な特徴数 k=2）。
        bound = sum(abs(o) * 0.5 * 3 / 50 for o in net.output_weights) + 0.5 * 3 + 0.5 / 50
        self.assertAlmostEqual(network.evaluate_features([0, 1]) / 50, net.predict([0, 1]), delta=bound)


if __name__ == "__main__":
    unittest.main()
