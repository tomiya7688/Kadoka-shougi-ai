"""山の上のプロペラスライム（Issue #399）の MBConv 盤面モデルの単体試験。

確かめること: 9x9 を縮小しない形状、SE の有無、拡張率・カーネル・Fused の構造、
残差の恒等性、不正な設定の拒否、大きさ別の初期構成、既存モデルの振り分けへの影響がないこと。
"""

from __future__ import annotations

import sys
import unittest
from dataclasses import replace
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import torch  # noqa: E402
from torch import nn  # noqa: E402

from learning_core.models import (  # noqa: E402
    EXPANSION_CONFIGS,
    KERNEL_CONFIGS,
    MBConvPV,
    ModelSpec,
    PROPELLER_PRESETS,
    _MBConvBlock,
    _SqueezeExcite,
    build_model,
    count_parameters,
    match_width_to_params,
    propeller_spec,
)

IN_SHAPE = (4, 9, 9)
POLICY_DIM = 20


# {
#   "責務": {"MBConvModelTest": "MBConv 盤面モデルの形状・構造・設定検査を行う"},
#   "処理": ["小さな ModelSpec で forward と構造を確かめる", "不正な設定が ValueError になることを確かめる"],
#   "引数": {},
#   "戻り値": {"result": "unittest の結果"}
# }
class MBConvModelTest(unittest.TestCase):
    # {"責務": {"_spec": "試験用の小さな ModelSpec を作る"}, "処理": ["引数を ModelSpec に入れる"], "引数": {"kwargs": "上書きする項目"}, "戻り値": {"spec": "ModelSpec"}}
    def _spec(self, **kwargs) -> ModelSpec:
        base = dict(kind="mbconv", in_shape=IN_SHAPE, policy_dim=POLICY_DIM, width=8, depth=2)
        base.update(kwargs)
        return ModelSpec(**base)

    # {"責務": {"test_forward_shapes": "方策と価値の形を確かめる"}, "処理": ["ランダム入力を流す"], "引数": {}, "戻り値": []}
    def test_forward_shapes(self) -> None:
        model = build_model(self._spec())
        self.assertIsInstance(model, MBConvPV)
        x = torch.randn(3, IN_SHAPE[0] * IN_SHAPE[1] * IN_SHAPE[2])
        logits, value = model(x)
        self.assertEqual(tuple(logits.shape), (3, POLICY_DIM))
        self.assertEqual(tuple(value.shape), (3,))
        self.assertTrue(bool((value.abs() <= 1.0).all()))

    # {"責務": {"test_no_downsample_keeps_9x9": "胴体の出力が 9x9 のまま保たれることを確かめる"}, "処理": ["stem と blocks だけを通す"], "引数": {}, "戻り値": []}
    def test_no_downsample_keeps_9x9(self) -> None:
        model = build_model(self._spec(width=8, depth=3))
        x = torch.randn(2, IN_SHAPE[0], IN_SHAPE[1], IN_SHAPE[2])
        h = model.blocks(model.stem(x))
        self.assertEqual(tuple(h.shape), (2, 8, 9, 9))

    # {"責務": {"test_se_off_and_on": "SE_ratio が 0 のとき SE がなく、正のとき SE があることを確かめる"}, "処理": ["SE の層を数える"], "引数": {}, "戻り値": []}
    def test_se_off_and_on(self) -> None:
        off = build_model(self._spec(se_ratio=0.0))
        on = build_model(self._spec(se_ratio=0.25))
        self.assertFalse(any(isinstance(m, _SqueezeExcite) for m in off.modules()))
        self.assertEqual(sum(isinstance(m, _SqueezeExcite) for m in on.modules()), 2)

    # {"責務": {"test_expansion_one_has_no_expand_conv": "拡張率 1 では 1x1 拡張層がなく depthwise が入力幅で作られることを確かめる"}, "処理": ["depthwise 畳み込みの groups と入出力を見る"], "引数": {}, "戻り値": []}
    def test_expansion_one_has_no_expand_conv(self) -> None:
        block = _MBConvBlock(8, 1, 3, 0.0, "mbconv")
        convs = [m for m in block.body.modules() if isinstance(m, nn.Conv2d)]
        self.assertEqual(len(convs), 2)
        depthwise = convs[0]
        self.assertEqual((depthwise.in_channels, depthwise.groups), (8, 8))

    # {"責務": {"test_expansion_ratio_sets_mid_width": "拡張率が中間の幅を決めることを確かめる"}, "処理": ["拡張後の 1x1 畳み込みの出力幅を見る"], "引数": {}, "戻り値": []}
    def test_expansion_ratio_sets_mid_width(self) -> None:
        for ratio in (2, 4, 6):
            block = _MBConvBlock(8, ratio, 3, 0.0, "mbconv")
            expand = next(m for m in block.body.modules() if isinstance(m, nn.Conv2d))
            self.assertEqual(expand.out_channels, 8 * ratio)

    # {"責務": {"test_kernel_size": "カーネルの大きさが設定どおりになることを確かめる"}, "処理": ["depthwise の kernel_size を見る"], "引数": {}, "戻り値": []}
    def test_kernel_size(self) -> None:
        for kernel in (3, 5, 7):
            block = _MBConvBlock(8, 2, kernel, 0.0, "mbconv")
            depthwise = [m for m in block.body.modules() if isinstance(m, nn.Conv2d) and m.groups > 1][0]
            self.assertEqual(depthwise.kernel_size, (kernel, kernel))

    # {"責務": {"test_fused_block_is_full_conv": "Fused は kxk の通常畳み込み 1 層で拡張し、depthwise を使わないことを確かめる"}, "処理": ["groups が 1 の畳み込みを数える"], "引数": {}, "戻り値": []}
    def test_fused_block_is_full_conv(self) -> None:
        block = _MBConvBlock(8, 4, 3, 0.0, "fused_mbconv")
        convs = [m for m in block.body.modules() if isinstance(m, nn.Conv2d)]
        self.assertEqual(len(convs), 2)
        self.assertEqual(convs[0].groups, 1)
        self.assertEqual(convs[0].out_channels, 32)
        self.assertEqual(convs[0].kernel_size, (3, 3))

    # {"責務": {"test_block_is_identity_when_last_norm_is_zero": "最後の正規化を 0 にすると残差ブロックが恒等写像になることを確かめる"}, "処理": ["最後の GroupNorm の重みと偏りを 0 にして通す"], "引数": {}, "戻り値": []}
    def test_block_is_identity_when_last_norm_is_zero(self) -> None:
        block = _MBConvBlock(8, 4, 3, 0.25, "mbconv")
        last_norm = [m for m in block.body.modules() if isinstance(m, nn.GroupNorm)][-1]
        with torch.no_grad():
            last_norm.weight.zero_()
            last_norm.bias.zero_()
        x = torch.randn(2, 8, 9, 9)
        self.assertTrue(torch.allclose(block(x), x))

    # {"責務": {"test_backward_flows": "損失から全パラメータに勾配が届くことを確かめる"}, "処理": ["方策と価値の和で逆伝播する"], "引数": {}, "戻り値": []}
    def test_backward_flows(self) -> None:
        model = build_model(self._spec(se_ratio=0.25, block="fused_mbconv"))
        x = torch.randn(4, IN_SHAPE[0] * IN_SHAPE[1] * IN_SHAPE[2])
        logits, value = model(x)
        (logits.sum() + value.sum()).backward()
        grads = [p.grad for p in model.parameters() if p.requires_grad]
        self.assertTrue(all(g is not None for g in grads))

    # {"責務": {"test_invalid_settings_are_rejected": "不正な設定が ValueError になることを確かめる"}, "処理": ["拡張率・カーネル・SE・ブロックを不正な値にして作る"], "引数": {}, "戻り値": []}
    def test_invalid_settings_are_rejected(self) -> None:
        bad = [
            dict(expansion=0),
            dict(kernel=2),
            dict(kernel=0),
            dict(se_ratio=1.5),
            dict(se_ratio=-0.1),
            dict(block="unknown"),
        ]
        for overrides in bad:
            with self.subTest(overrides=overrides):
                with self.assertRaises(ValueError):
                    build_model(self._spec(**overrides))

    # {"責務": {"test_propeller_presets": "大きさ別の初期構成と未知の大きさの拒否を確かめる"}, "処理": ["S/M/L/XL の幅と深さを見る", "未知の名前を渡す"], "引数": {}, "戻り値": []}
    def test_propeller_presets(self) -> None:
        self.assertEqual(tuple(PROPELLER_PRESETS), ("S", "M", "L", "XL"))
        widths = [PROPELLER_PRESETS[k]["width"] for k in ("S", "M", "L", "XL")]
        self.assertEqual(widths, sorted(widths))
        for size in PROPELLER_PRESETS:
            spec = propeller_spec(size, IN_SHAPE, POLICY_DIM)
            self.assertEqual(spec.kind, "mbconv")
            self.assertEqual(spec.width, PROPELLER_PRESETS[size]["width"])
            self.assertEqual(spec.depth, PROPELLER_PRESETS[size]["depth"])
        with self.assertRaises(ValueError):
            propeller_spec("XXL", IN_SHAPE, POLICY_DIM)

    # {"責務": {"test_to_dict_has_new_fields": "保存用の辞書に新しい項目が入ることを確かめる"}, "処理": ["to_dict の鍵を見る"], "引数": {}, "戻り値": []}
    def test_to_dict_has_new_fields(self) -> None:
        record = self._spec().to_dict()
        for key in ("expansion", "kernel", "se_ratio", "block"):
            self.assertIn(key, record)
        self.assertEqual(record["in_shape"], list(IN_SHAPE))

    # {"責務": {"test_parameter_count_matches_model": "count_parameters が実モデルの重み総数と一致することを確かめる"}, "処理": ["小さな ModelSpec で数を比べる"], "引数": {}, "戻り値": []}
    def test_parameter_count_matches_model(self) -> None:
        spec = self._spec()
        expected = sum(p.numel() for p in build_model(spec).parameters())
        self.assertEqual(count_parameters(spec), expected)

    # {"責務": {"test_parameter_count_grows_with_size": "大きさ・拡張率を上げると重み総数が増えることを確かめる"}, "処理": ["S/M/L/XL と拡張率 2/4/6 の重み総数が単調増加することを見る"], "引数": {}, "戻り値": []}
    def test_parameter_count_grows_with_size(self) -> None:
        sizes = [count_parameters(propeller_spec(s, IN_SHAPE, POLICY_DIM)) for s in ("S", "M", "L", "XL")]
        self.assertEqual(sizes, sorted(set(sizes)))
        ratios = [count_parameters(propeller_spec("S", IN_SHAPE, POLICY_DIM, expansion=r)) for r in (2, 4, 6)]
        self.assertEqual(ratios, sorted(set(ratios)))

    # {"責務": {"test_comparison_configs_build_and_run": "拡張率 2/4/6 とカーネル 3/5/7 の全設定が作れて流せることを確かめる"}, "処理": ["各設定で ModelSpec を作り、形を見る"], "引数": {}, "戻り値": []}
    def test_comparison_configs_build_and_run(self) -> None:
        self.assertEqual(EXPANSION_CONFIGS, (2, 4, 6))
        self.assertEqual(KERNEL_CONFIGS, (3, 5, 7))
        x = torch.randn(2, 4 * 9 * 9)
        for r in EXPANSION_CONFIGS:
            for k in KERNEL_CONFIGS:
                model = build_model(self._spec(expansion=r, kernel=k))
                logits, value = model(x)
                self.assertEqual(tuple(logits.shape), (2, POLICY_DIM))
                self.assertEqual(tuple(value.shape), (2,))

    # {"責務": {"test_match_width_hits_exact_count": "目標がある幅の重み総数と一致する時、その幅を返すことを確かめる"}, "処理": ["幅 32 の重み総数を目標にして探す"], "引数": {}, "戻り値": []}
    def test_match_width_hits_exact_count(self) -> None:
        template = self._spec(width=8)
        target = count_parameters(replace(template, width=32))
        self.assertEqual(match_width_to_params(template, target, low=8, high=64), 32)

    # {"責務": {"test_match_width_picks_nearest": "目標に最も近い幅を返すことを確かめる"}, "処理": ["幅 16 と 24 の間の目標で、近い方を返すことを見る"], "引数": {}, "戻り値": []}
    def test_match_width_picks_nearest(self) -> None:
        template = self._spec(width=8)
        lo = count_parameters(replace(template, width=16))
        hi = count_parameters(replace(template, width=24))
        near_lo = lo + (hi - lo) // 4
        self.assertEqual(match_width_to_params(template, near_lo, low=16, high=24), 16)
        near_hi = hi - (hi - lo) // 4
        self.assertEqual(match_width_to_params(template, near_hi, low=16, high=24), 24)

    # {"責務": {"test_match_width_rejects_bad_range": "不正な目標や範囲が ValueError になることを確かめる"}, "処理": ["0 以下の目標、8 の倍数でない幅、逆順の範囲を渡す"], "引数": {}, "戻り値": []}
    def test_match_width_rejects_bad_range(self) -> None:
        template = self._spec()
        with self.assertRaises(ValueError):
            match_width_to_params(template, 0)
        with self.assertRaises(ValueError):
            match_width_to_params(template, 100, low=10, high=64)
        with self.assertRaises(ValueError):
            match_width_to_params(template, 100, low=64, high=32)

    # {"責務": {"test_existing_kinds_unchanged": "既存の種類の振り分けが変わらないことを確かめる"}, "処理": ["resnet の振り分けを見る"], "引数": {}, "戻り値": []}
    def test_existing_kinds_unchanged(self) -> None:
        from learning_core.models import ResNetPV

        model = build_model(ModelSpec("resnet", IN_SHAPE, POLICY_DIM, width=8, depth=1))
        self.assertIsInstance(model, ResNetPV)


if __name__ == "__main__":
    unittest.main()
