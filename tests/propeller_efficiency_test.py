"""山の上のプロペラスライム（Issue #399）の効率評価の純粋関数の単体試験。

確かめること: パラメータ数と MACs の数え方、パラメータ数を合わせる幅の選び方、
効率比の分母が 0 のときの None、Pareto frontier の支配判定。
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import torch  # noqa: E402
from torch import nn  # noqa: E402

from learning_core.models import ModelSpec, build_model  # noqa: E402
from learning_core.propeller_efficiency import (  # noqa: E402
    closest_width,
    count_macs,
    count_parameters,
    efficiency_ratios,
    pareto_frontier,
    pure_reference_spec,
)


# {
#   "責務": {"_Flat": "平坦な入力を受けて単一の層を通す試験用の包み"},
#   "フィールド": {"layer": "試験する層"}
# }
class _Flat(nn.Module):
    # {"責務": {"__init__": "層を持つ"}, "処理": ["層を保存する"], "引数": {"layer": "nn.Module"}, "戻り値": []}
    def __init__(self, layer: nn.Module) -> None:
        super().__init__()
        self.layer = layer

    # {"責務": {"forward": "平坦な入力を層に通す"}, "処理": ["Conv2d 用の 9x9 に戻すかそのまま通す"], "引数": {"x": "(N, 長さ)"}, "戻り値": {"y": "層の出力"}}
    def forward(self, x):
        if isinstance(self.layer, nn.Conv2d):
            return self.layer(x.reshape(x.shape[0], 2, 9, 9))
        return self.layer(x)


# {
#   "責務": {"PropellerEfficiencyTest": "効率評価の純粋関数を検査する"},
#   "処理": ["小さな層とモデルで数を確かめる", "境界条件を確かめる"],
#   "引数": {},
#   "戻り値": {"result": "unittest の結果"}
# }
class PropellerEfficiencyTest(unittest.TestCase):
    # {"責務": {"test_count_parameters": "パラメータ数が要素数の合計と一致することを確かめる"}, "処理": ["Linear の要素数を手で求めて比べる"], "引数": {}, "戻り値": []}
    def test_count_parameters(self) -> None:
        layer = nn.Linear(10, 3)
        self.assertEqual(count_parameters(layer), 10 * 3 + 3)

    # {"責務": {"test_count_macs_conv": "Conv2d の MACs が 出力要素数 * 入力/groups * カーネル面積 に一致することを確かめる"}, "処理": ["2→4 チャンネル、3x3、9x9 の畳み込みを流す"], "引数": {}, "戻り値": []}
    def test_count_macs_conv(self) -> None:
        conv = nn.Conv2d(2, 4, 3, padding=1, bias=False)
        self.assertEqual(count_macs(_Flat(conv), 2 * 9 * 9), 4 * 9 * 9 * 2 * 9)

    # {"責務": {"test_count_macs_linear": "Linear の MACs が 出力幅 * 入力幅 に一致することを確かめる"}, "処理": ["10→3 の線形層を流す"], "引数": {}, "戻り値": []}
    def test_count_macs_linear(self) -> None:
        self.assertEqual(count_macs(_Flat(nn.Linear(10, 3)), 10), 30)

    # {"責務": {"test_count_macs_restores_mode": "数えた後にモデルの学習モードと hook が元に戻ることを確かめる"}, "処理": ["学習モードのモデルで数えて状態を見る"], "引数": {}, "戻り値": []}
    def test_count_macs_restores_mode(self) -> None:
        model = build_model(ModelSpec("mbconv", (4, 9, 9), 20, width=8, depth=1))
        model.train()
        macs = count_macs(model, 4 * 9 * 9)
        self.assertGreater(macs, 0)
        self.assertTrue(model.training)
        self.assertEqual(sum(len(m._forward_hooks) for m in model.modules()), 0)

    # {"責務": {"test_closest_width": "目標に最も近い幅を選び、同点は小さい幅にすることを確かめる"}, "処理": ["幅の 2 乗をパラメータ数とみなして選ぶ"], "引数": {}, "戻り値": []}
    def test_closest_width(self) -> None:
        self.assertEqual(closest_width(50, [6, 7, 8], lambda w: w * w), (7, 49))
        self.assertEqual(closest_width(50, [8, 6], lambda w: w * w), (6, 36))

    # {"責務": {"test_closest_width_empty": "候補が空なら ValueError になることを確かめる"}, "処理": ["空の候補で呼ぶ"], "引数": {}, "戻り値": []}
    def test_closest_width_empty(self) -> None:
        with self.assertRaises(ValueError):
            closest_width(1, [], lambda w: w)

    # {"責務": {"test_efficiency_ratios": "分母が正のときの比を確かめる"}, "処理": ["Elo 100 を各分母で割る"], "引数": {}, "戻り値": []}
    def test_efficiency_ratios(self) -> None:
        ratios = efficiency_ratios(100.0, 2.0, 2_000_000_000, 500.0)
        self.assertEqual(ratios["elo_per_ms"], 50.0)
        self.assertEqual(ratios["elo_per_gmacs"], 50.0)
        self.assertEqual(ratios["elo_per_mb"], 0.2)

    # {"責務": {"test_efficiency_ratios_missing": "計測がない・分母が 0 の比は None になることを確かめる"}, "処理": ["計測を None や 0 にして呼ぶ"], "引数": {}, "戻り値": []}
    def test_efficiency_ratios_missing(self) -> None:
        ratios = efficiency_ratios(100.0, None, 0, None)
        self.assertEqual(ratios, {"elo_per_ms": None, "elo_per_gmacs": None, "elo_per_mb": None})

    # {"責務": {"test_pareto_frontier": "強さが高く・コストが低い候補だけが残ることを確かめる"}, "処理": ["支配される候補を含む列を渡す"], "引数": {}, "戻り値": []}
    def test_pareto_frontier(self) -> None:
        points = [("a", 10.0, 5.0), ("b", 10.0, 3.0), ("c", 8.0, 3.0), ("d", 12.0, 9.0)]
        self.assertEqual(pareto_frontier(points), [("b", 10.0, 3.0), ("d", 12.0, 9.0)])

    # {"責務": {"test_pareto_frontier_empty": "空の入力では空を返すことを確かめる"}, "処理": ["空の列で呼ぶ"], "引数": {}, "戻り値": []}
    def test_pareto_frontier_empty(self) -> None:
        self.assertEqual(pareto_frontier([]), [])

    # {"責務": {"test_pure_reference_spec": "純粋参照の名前が SE・ブロックの構成に対応することを確かめる"}, "処理": ["3 つの名前から ModelSpec を作り、SE とブロックを見る", "未知の名前を拒否する"], "引数": {}, "戻り値": []}
    def test_pure_reference_spec(self) -> None:
        mb = pure_reference_spec("pure_board_mbconv_v1", "S", (4, 9, 9), 20)
        mb_se = pure_reference_spec("pure_board_mbconv_se_v1", "S", (4, 9, 9), 20)
        fused = pure_reference_spec("pure_board_fused_mbconv_v1", "S", (4, 9, 9), 20)
        self.assertEqual((mb.block, mb.se_ratio), ("mbconv", 0.0))
        self.assertEqual((mb_se.block, mb_se.se_ratio), ("mbconv", 0.25))
        self.assertEqual((fused.block, fused.se_ratio), ("fused_mbconv", 0.0))
        with self.assertRaises(ValueError):
            pure_reference_spec("pure_unknown", "S", (4, 9, 9), 20)


if __name__ == "__main__":
    unittest.main()
