"""魔女ヒヒル（Issue #402）の融合モデルの単体テスト。

形状・価値の範囲・mode ごとの層の有無・局所と全体の到達範囲・設定値の検査を確かめる。
"""

import sys
import unittest
from pathlib import Path

import torch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from learning_core.hybrid_models import (  # noqa: E402
    HybridSpec,
    _relative_index,
    attention_entropy,
    average_attention_distance,
    benchmark_latency,
    build_hybrid,
    count_parameters,
    head_diversity,
    hybrid_gain,
    is_hybrid_success,
)

IN_SHAPE = (6, 9, 9)
POLICY_DIM = 10


def _small(**kwargs) -> HybridSpec:
    # テストを速くするための小さな設定。既定値は本体の HybridSpec 側
    base = dict(in_shape=IN_SHAPE, policy_dim=POLICY_DIM, cnn_blocks=2, dim=16, attn_layers=1, heads=2)
    base.update(kwargs)
    return HybridSpec(**base)


class HybridModelShapeTest(unittest.TestCase):
    # {"責務": {"test_shapes_for_all_combinations": "全ての mode・融合・文脈・位置符号で出力の形と価値の範囲を確かめる"}, "処理": ["組み合わせごとにモデルを作る", "方策の形・価値の形・WDL の確率の和を確かめる"], "引数": {}, "戻り値": []}
    def test_shapes_for_all_combinations(self):
        x = torch.randn(3, IN_SHAPE[0] * 81)
        for mode in ("hybrid", "cnn_only", "attention_only"):
            for fusion in ("sequential", "residual"):
                for context in ("none", "global_token"):
                    for pos in ("learned", "file_rank", "relative", "none"):
                        with self.subTest(mode=mode, fusion=fusion, context=context, pos=pos):
                            model = build_hybrid(_small(mode=mode, fusion=fusion, context=context, pos=pos)).eval()
                            logits, value = model(x)
                            self.assertEqual(tuple(logits.shape), (3, POLICY_DIM))
                            self.assertEqual(tuple(value.shape), (3,))
                            self.assertTrue(bool(((value >= -1) & (value <= 1)).all()))
                            _, wdl_logits = model.forward_wdl(x)
                            self.assertEqual(tuple(wdl_logits.shape), (3, 3))
                            probs = torch.softmax(wdl_logits, dim=1)
                            self.assertTrue(torch.allclose(probs.sum(dim=1), torch.ones(3), atol=1e-5))
                            self.assertTrue(torch.allclose(value, probs[:, 0] - probs[:, 2], atol=1e-6))

    # {"責務": {"test_token_count_and_global_token": "文脈トークンが先頭に 1 つ付き、cnn_only では付かないことを確かめる"}, "処理": ["global_token の hybrid と cnn_only でトークン数を比べる"], "引数": {}, "戻り値": []}
    def test_token_count_and_global_token(self):
        x = torch.randn(2, IN_SHAPE[0] * 81)
        with_global = build_hybrid(_small(context="global_token")).eval()
        self.assertEqual(tuple(with_global.forward_tokens(x).shape), (2, 82, 16))
        no_global = build_hybrid(_small(context="none")).eval()
        self.assertEqual(tuple(no_global.forward_tokens(x).shape), (2, 81, 16))
        cnn_only = build_hybrid(_small(mode="cnn_only", context="global_token")).eval()
        self.assertIsNone(cnn_only.global_token)
        self.assertEqual(tuple(cnn_only.forward_tokens(x).shape), (2, 81, 16))


class HybridModelStructureTest(unittest.TestCase):
    # {"責務": {"test_mode_selects_layers": "mode に応じて CNN・埋め込み・エンコーダの有無が変わることを確かめる"}, "処理": ["mode ごとに属性の有無を見る", "attn_layers の数だけエンコーダ層があるか見る"], "引数": {}, "戻り値": []}
    def test_mode_selects_layers(self):
        hybrid = build_hybrid(_small(mode="hybrid"))
        self.assertIsNotNone(hybrid.cnn)
        self.assertIsNone(hybrid.embed)
        self.assertEqual(len(hybrid.encoder.layers), 1)
        cnn_only = build_hybrid(_small(mode="cnn_only"))
        self.assertIsNotNone(cnn_only.cnn)
        self.assertIsNone(cnn_only.encoder)
        attn_only = build_hybrid(_small(mode="attention_only"))
        self.assertIsNone(attn_only.cnn)
        self.assertIsNotNone(attn_only.embed)
        self.assertEqual(len(attn_only.encoder.layers), 1)

    # {"責務": {"test_local_only_cannot_reach_far_square": "CNN のみは受容野の外の升の入力が別の升のトークンに届かず、Attention 融合は届くことを確かめる"}, "処理": ["評価モードで遠い升（8,8）の入力に対する近い升（0,0）のトークンの勾配を求める", "cnn_only の勾配が 0、hybrid の勾配が 0 でないことを比べる"], "引数": {}, "戻り値": []}
    def test_local_only_cannot_reach_far_square(self):
        # cnn_blocks=1 の受容野は半径 3 なので、距離 8 の升には届かない
        # 入力を固定 seed で作る（未固定だと ReLU で勾配が消える入力が偶に出て、試験が不安定になるため）
        torch.manual_seed(0)
        x = torch.randn(1, IN_SHAPE[0] * 81, requires_grad=True)
        far_index = [c * 81 + 80 for c in range(IN_SHAPE[0])]

        def grad_to_far(model):
            model.eval()
            x.grad = None
            tokens = model.forward_tokens(x)
            # 文脈トークンが無い設定なので先頭が升 0（(0,0)）
            tokens[0, 0].sum().backward()
            return x.grad[0, far_index].abs().sum().item()

        torch.manual_seed(0)
        cnn_only_grad = grad_to_far(build_hybrid(_small(mode="cnn_only", cnn_blocks=1)))
        torch.manual_seed(0)
        hybrid_grad = grad_to_far(build_hybrid(_small(mode="hybrid", cnn_blocks=1)))
        self.assertEqual(cnn_only_grad, 0.0)
        self.assertGreater(hybrid_grad, 0.0)

    # {"責務": {"test_default_spec_values": "既定値が Issue #402 の初期値（D=192・Attention 2 層・CNN 4 ブロック）であることを確かめる"}, "処理": ["既定の HybridSpec を作る", "既定の構造を作ってパラメータ数が正であることを見る"], "引数": {}, "戻り値": []}
    def test_default_spec_values(self):
        spec = HybridSpec(in_shape=IN_SHAPE, policy_dim=POLICY_DIM)
        self.assertEqual((spec.cnn_blocks, spec.dim, spec.attn_layers, spec.heads), (4, 192, 2, 4))
        self.assertGreater(count_parameters(build_hybrid(spec)), 0)
        self.assertEqual(spec.to_dict()["in_shape"], list(IN_SHAPE))


class HybridSpecValidationTest(unittest.TestCase):
    # {"責務": {"test_rejects_invalid_spec": "盤の大きさ・列挙外の値・heads で割り切れない dim を拒否することを確かめる"}, "処理": ["不正な設定を作り ValueError を確かめる"], "引数": {}, "戻り値": []}
    def test_rejects_invalid_spec(self):
        with self.assertRaises(ValueError):
            HybridSpec(in_shape=(6, 8, 8), policy_dim=POLICY_DIM)
        with self.assertRaises(ValueError):
            _small(mode="unknown")
        with self.assertRaises(ValueError):
            _small(fusion="interleaved")
        with self.assertRaises(ValueError):
            _small(context="side")
        with self.assertRaises(ValueError):
            _small(pos="diagonal")
        with self.assertRaises(ValueError):
            _small(dim=18, heads=4)
        with self.assertRaises(ValueError):
            _small(cnn_blocks=-1)


class HybridGainTest(unittest.TestCase):
    # {"責務": {"test_gain_uses_the_better_ablation": "HybridGain が CNN のみと Attention のみの高い方との差になることを確かめる"}, "処理": ["数値の組で差を求める", "成功判定が gain > 0 と一致するか見る"], "引数": {}, "戻り値": []}
    def test_gain_uses_the_better_ablation(self):
        self.assertEqual(hybrid_gain(1500.0, 1400.0, 1450.0), 50.0)
        self.assertEqual(hybrid_gain(1400.0, 1500.0, 1450.0), -100.0)
        self.assertTrue(is_hybrid_success(50.0))
        self.assertFalse(is_hybrid_success(0.0))
        self.assertFalse(is_hybrid_success(-1.0))


class AttentionDiagnosticTest(unittest.TestCase):
    # {"責務": {"test_uniform_and_self_attention": "一様な注意は最大エントロピー ln 81、自分だけを見る注意はエントロピー 0 と距離 0 になることを確かめる"}, "処理": ["一様な重みと単位行列の重みで診断値を求める", "期待値と比べる"], "引数": {}, "戻り値": []}
    def test_uniform_and_self_attention(self):
        n = 81
        uniform = torch.full((1, n, n), 1.0 / n)
        self.assertTrue(torch.allclose(attention_entropy(uniform), torch.full((1, n), torch.log(torch.tensor(float(n)))), atol=1e-5))
        identity = torch.eye(n).unsqueeze(0)
        self.assertTrue(torch.allclose(attention_entropy(identity), torch.zeros(1, n), atol=1e-6))
        self.assertTrue(torch.allclose(average_attention_distance(identity), torch.zeros(1, n)))

    # {"責務": {"test_chebyshev_distance_to_corner": "升 0（1 一）から升 80（9 九）へ注意が向くと距離 8 になることを確かめる"}, "処理": ["升 0 だけが升 80 を見る重みを作る", "升 0 の平均距離が 8 であることを見る"], "引数": {}, "戻り値": []}
    def test_chebyshev_distance_to_corner(self):
        weights = torch.zeros(1, 81, 81)
        weights[0, 0, 80] = 1.0
        distance = average_attention_distance(weights)
        self.assertAlmostEqual(float(distance[0, 0]), 8.0, places=5)

    # {"責務": {"test_head_diversity_extremes": "全ヘッドが同じ注意なら 0、互いに素な注意なら 1 になることを確かめる。ヘッドが 1 つなら 0"}, "処理": ["同じ一様な重みを 3 ヘッド並べて 0 を見る", "升 0 だけを見るヘッドと升 80 だけを見るヘッドで 1 を見る", "ヘッド 1 つで 0 を見る"], "引数": {}, "戻り値": []}
    def test_head_diversity_extremes(self):
        n = 81
        same = torch.full((1, 3, n, n), 1.0 / n)
        self.assertTrue(torch.allclose(head_diversity(same), torch.zeros(1), atol=1e-6))
        disjoint = torch.zeros(1, 2, n, n)
        disjoint[0, 0, :, 0] = 1.0
        disjoint[0, 1, :, 80] = 1.0
        self.assertAlmostEqual(float(head_diversity(disjoint)[0]), 1.0, places=5)
        single = torch.full((2, 1, n, n), 1.0 / n)
        self.assertTrue(torch.allclose(head_diversity(single), torch.zeros(2)))

    # {"責務": {"test_rejects_wrong_shape": "末尾が 81x81 でない注意重みを拒否することを確かめる"}, "処理": ["8x8 の重みを渡して ValueError を確かめる", "ヘッド次元がない重みも拒否する"], "引数": {}, "戻り値": []}
    def test_rejects_wrong_shape(self):
        with self.assertRaises(ValueError):
            attention_entropy(torch.zeros(1, 8, 8))
        with self.assertRaises(ValueError):
            average_attention_distance(torch.zeros(1, 8, 8))
        with self.assertRaises(ValueError):
            head_diversity(torch.zeros(1, 81, 81))


class RelativePositionTest(unittest.TestCase):
    # {"責務": {"test_relative_index_range": "相対位置の添字が 0 から 288 に収まり、同じ升は同じ添字になることを確かめる"}, "処理": ["添字の形と範囲を確かめる", "対角（同じ升）の添字が中心の値 144 になることを確かめる", "同じ筋と段の差の組は同じ添字になることを確かめる"], "引数": {}, "戻り値": []}
    def test_relative_index_range(self):
        index = _relative_index()
        self.assertEqual(tuple(index.shape), (81, 81))
        self.assertEqual(int(index.min()), 0)
        self.assertEqual(int(index.max()), 288)
        self.assertTrue(bool((index.diagonal() == 144).all()))
        # 升 0 と 1（筋の差 1）と、升 10 と 11（同じ差）の添字は一致する
        self.assertEqual(int(index[0, 1]), int(index[10, 11]))

    # {"責務": {"test_zero_table_matches_no_position": "表が 0 のままなら位置符号なし（none）と同じ出力になることを確かめる"}, "処理": ["relative のモデルを作って none へ重みを移す", "表が 0 のとき両者の方策と価値が一致することを確かめる"], "引数": {}, "戻り値": []}
    def test_zero_table_matches_no_position(self):
        torch.manual_seed(0)
        relative = build_hybrid(_small(pos="relative")).eval()
        none = build_hybrid(_small(pos="none")).eval()
        none.load_state_dict(relative.state_dict(), strict=False)
        x = torch.randn(2, IN_SHAPE[0] * 81)
        with torch.no_grad():
            rel_logits, rel_value = relative(x)
            none_logits, none_value = none(x)
        self.assertTrue(torch.allclose(rel_logits, none_logits, atol=1e-6))
        self.assertTrue(torch.allclose(rel_value, none_value, atol=1e-6))

    # {"責務": {"test_bias_changes_output": "表を変えると出力が変わり、文脈トークンがあるとバイアスの形が 82x82 になることを確かめる"}, "処理": ["表を 0 と乱数にして出力を比べる", "文脈トークンありのマスクの形と先頭の行が 0 であることを確かめる"], "引数": {}, "戻り値": []}
    def test_bias_changes_output(self):
        torch.manual_seed(1)
        model = build_hybrid(_small(pos="relative", context="global_token")).eval()
        x = torch.randn(2, IN_SHAPE[0] * 81)
        with torch.no_grad():
            before, _ = model(x)
            model.rel_table.normal_()
            after, _ = model(x)
            mask = model._attention_bias(2)
        self.assertFalse(torch.allclose(before, after, atol=1e-6))
        self.assertEqual(tuple(mask.shape), (2 * 2, 82, 82))
        self.assertTrue(bool((mask[:, 0, :] == 0).all()))
        self.assertTrue(bool((mask[:, :, 0] == 0).all()))

    # {"責務": {"test_no_table_without_attention": "cnn_only では相対位置の表を作らないことを確かめる"}, "処理": ["cnn_only の relative で rel_table が None であることを確かめる"], "引数": {}, "戻り値": []}
    def test_no_table_without_attention(self):
        model = build_hybrid(_small(mode="cnn_only", pos="relative"))
        self.assertIsNone(model.rel_table)


class LatencyBenchmarkTest(unittest.TestCase):
    # {"責務": {"test_returns_latency_per_batch": "バッチ大きさごとに正の遅延が返ることを確かめる（速度の値は見ない）"}, "処理": ["小さなモデルで batch 1 と 4 を測る", "キーが指定の大きさと一致し、値が正であることを確かめる"], "引数": {}, "戻り値": []}
    def test_returns_latency_per_batch(self):
        model = build_hybrid(_small())
        result = benchmark_latency(model, [1, 4], repeats=2)
        self.assertEqual(sorted(result.keys()), [1, 4])
        self.assertTrue(all(value > 0 for value in result.values()))

    # {"責務": {"test_rejects_invalid_arguments": "繰り返し 0 とバッチ大きさ 0 を拒否することを確かめる"}, "処理": ["repeats が 0 の場合と batch が 0 の場合に ValueError を確かめる"], "引数": {}, "戻り値": []}
    def test_rejects_invalid_arguments(self):
        model = build_hybrid(_small())
        with self.assertRaises(ValueError):
            benchmark_latency(model, [1], repeats=0)
        with self.assertRaises(ValueError):
            benchmark_latency(model, [0], repeats=1)


if __name__ == "__main__":
    unittest.main()
