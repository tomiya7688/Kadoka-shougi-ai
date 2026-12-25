"""行動履歴つき Transformer（Issue #245）の検査。標準ライブラリの unittest と torch（CPU）を使う。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

import torch

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

from learning_core.history_model import (  # noqa: E402
    HistorySpec,
    HistoryTransformerPV,
    build_history_window,
    history_attention_mask,
    history_sensitivity,
    state_only_spec,
)


# {
#   "責務": {"HistoryModelTest": "履歴窓・注意マスク・履歴つきモデルの形、依存、勾配を確かめる"},
#   "処理": ["履歴窓の埋め方と範囲外の拒否を確認する", "注意マスクが未来の履歴だけを遮断することを確認する", "履歴の有無で出力が変わり、baseline が履歴を受け付けないことを確認する", "勾配が行動埋め込みまで届くことを確認する"],
#   "補足": ["盤面は 2x3x3（9 マス）、履歴は 4 件の小さな構成で確かめる"]
# }
class HistoryModelTest(unittest.TestCase):
    # {"責務": {"_small_spec": "検査用の小さな HistorySpec を作る"}, "処理": ["盤面 2x3x3、方策 12、語彙 10、履歴 4 を固定する"], "引数": {}, "戻り値": "HistorySpec"}
    def _small_spec(self) -> HistorySpec:
        return HistorySpec(in_shape=(2, 3, 3), policy_dim=12, vocab_size=10, history_len=4, width=16, depth=1, heads=2)

    # {"責務": {"_inputs": "盤面と履歴の入力を固定の乱数で作る"}, "処理": ["盤面は (2, 18) の乱数", "履歴は 2 件とも [0, 0, 3, 5]"], "引数": {}, "戻り値": "(盤面, 履歴) の組"}
    def _inputs(self):
        torch.manual_seed(0)
        x = torch.randn(2, 18)
        hist = torch.tensor([[0, 0, 3, 5], [0, 0, 3, 5]], dtype=torch.long)
        return x, hist

    # {"責務": {"test_window_pads_left_and_keeps_recent": "履歴窓が左を埋め、最新の着手を末尾に残すことを確かめる"}, "処理": ["5 件の着手から長さ 3 の窓を取る", "足りない場合は左を 0 で埋める"], "引数": {}, "戻り値": []}
    def test_window_pads_left_and_keeps_recent(self) -> None:
        self.assertEqual(build_history_window([1, 2, 3, 4, 5], 3, 10), [3, 4, 5])
        self.assertEqual(build_history_window([7], 3, 10), [0, 0, 7])
        self.assertEqual(build_history_window([], 2, 10), [0, 0])

    # {"責務": {"test_window_length_zero_is_empty": "履歴長 0 の窓が空になることを確かめる"}, "処理": ["長さ 0 の窓を取る"], "引数": {}, "戻り値": []}
    def test_window_length_zero_is_empty(self) -> None:
        self.assertEqual(build_history_window([1, 2, 3], 0, 10), [])

    # {"責務": {"test_window_rejects_bad_input": "負の長さと範囲外の行動 ID を拒否することを確かめる"}, "処理": ["負の長さを渡す", "0 と語彙数以上の ID を渡す"], "引数": {}, "戻り値": []}
    def test_window_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            build_history_window([1], -1, 10)
        with self.assertRaises(ValueError):
            build_history_window([0], 2, 10)
        with self.assertRaises(ValueError):
            build_history_window([10], 2, 10)

    # {"責務": {"test_mask_blocks_only_future_history": "注意マスクが未来の履歴だけを遮断することを確かめる"}, "処理": ["盤面 2 マス、履歴 3 件の 5x5 マスクを手で書いた期待値と比べる"], "引数": {}, "戻り値": []}
    def test_mask_blocks_only_future_history(self) -> None:
        mask = history_attention_mask(2, 3)
        expected = [
            [False, False, False, False, False],
            [False, False, False, False, False],
            [False, False, False, True, True],
            [False, False, False, False, True],
            [False, False, False, False, False],
        ]
        self.assertEqual(mask.tolist(), expected)

    # {"責務": {"test_output_shape_and_value_range": "方策と価値の形、価値の範囲を確かめる"}, "処理": ["2 件の入力で forward する", "logits は (2, 12)、value は (2,) で [-1, 1] に入ることを確かめる"], "引数": {}, "戻り値": []}
    def test_output_shape_and_value_range(self) -> None:
        model = HistoryTransformerPV(self._small_spec()).eval()
        x, hist = self._inputs()
        with torch.no_grad():
            logits, value = model(x, hist)
        self.assertEqual(tuple(logits.shape), (2, 12))
        self.assertEqual(tuple(value.shape), (2,))
        self.assertTrue(bool((value.abs() <= 1.0).all()))

    # {"責務": {"test_history_changes_output": "履歴の内容で出力が変わり、同じ履歴なら変わらないことを確かめる"}, "処理": ["同じ盤面で履歴の末尾だけ変えて比べる", "同じ入力を 2 回通して一致を見る"], "引数": {}, "戻り値": []}
    def test_history_changes_output(self) -> None:
        model = HistoryTransformerPV(self._small_spec()).eval()
        x, hist = self._inputs()
        other = hist.clone()
        other[:, 3] = 6
        with torch.no_grad():
            logits_a, value_a = model(x, hist)
            logits_a2, _ = model(x, hist)
            logits_b, value_b = model(x, other)
        self.assertTrue(torch.allclose(logits_a, logits_a2))
        self.assertGreater(float((logits_a - logits_b).abs().max()), 0.0)
        self.assertGreater(float((value_a - value_b).abs().max()), 0.0)

    # {"責務": {"test_baseline_ignores_history_and_rejects_it": "履歴長 0 の baseline が空の履歴を受け、履歴を渡すと拒否することを確かめる"}, "処理": ["state_only_spec で baseline を作る", "空の履歴で forward する", "長さ 4 の履歴を渡すと ValueError になることを確かめる"], "引数": {}, "戻り値": []}
    def test_baseline_ignores_history_and_rejects_it(self) -> None:
        baseline_spec = state_only_spec(self._small_spec())
        self.assertEqual(baseline_spec.history_len, 0)
        model = HistoryTransformerPV(baseline_spec).eval()
        x, hist = self._inputs()
        with torch.no_grad():
            logits, value = model(x, torch.zeros(2, 0, dtype=torch.long))
            logits_none, _ = model(x)
        self.assertEqual(tuple(logits.shape), (2, 12))
        self.assertTrue(torch.allclose(logits, logits_none))
        self.assertIsNone(model.action_embed)
        with self.assertRaises(ValueError):
            model(x, hist)

    # {"責務": {"test_gradient_reaches_action_embedding": "損失の勾配が使われた行動 ID の埋め込みまで届くことを確かめる"}, "処理": ["logits と value の和で逆伝播する", "使われた ID 3 と 5 の勾配が 0 でないことを確かめる"], "引数": {}, "戻り値": []}
    def test_gradient_reaches_action_embedding(self) -> None:
        model = HistoryTransformerPV(self._small_spec())
        x, hist = self._inputs()
        logits, value = model(x, hist)
        (logits.sum() + value.sum()).backward()
        grad = model.action_embed.weight.grad
        self.assertIsNotNone(grad)
        self.assertGreater(float(grad[3].abs().sum()), 0.0)
        self.assertGreater(float(grad[5].abs().sum()), 0.0)

    # {"責務": {"test_history_sensitivity_measures_history_effect": "履歴だけを変えた出力差を測り、同じ履歴なら 0、baseline では拒否することを確かめる"}, "処理": ["同じ履歴で差を測ると 0 になることを確かめる", "履歴の末尾を変えると差が 0 より大きいことを確かめる", "履歴長 0 の baseline で ValueError になることを確かめる"], "引数": {}, "戻り値": []}
    def test_history_sensitivity_measures_history_effect(self) -> None:
        model = HistoryTransformerPV(self._small_spec()).eval()
        x, hist = self._inputs()
        other = hist.clone()
        other[:, 3] = 6
        policy_same, value_same = history_sensitivity(model, x, hist, hist.clone())
        self.assertEqual((policy_same, value_same), (0.0, 0.0))
        policy_diff, value_diff = history_sensitivity(model, x, hist, other)
        self.assertGreater(policy_diff, 0.0)
        self.assertGreater(value_diff, 0.0)
        baseline = HistoryTransformerPV(state_only_spec(self._small_spec())).eval()
        with self.assertRaises(ValueError):
            history_sensitivity(baseline, x, torch.zeros(2, 0, dtype=torch.long), torch.zeros(2, 0, dtype=torch.long))

    # {"責務": {"test_invalid_spec_is_rejected": "width が heads で割り切れない場合などを拒否することを確かめる"}, "処理": ["width 15 と heads 4 で作る", "vocab_size 1 で作る"], "引数": {}, "戻り値": []}
    def test_invalid_spec_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            HistoryTransformerPV(HistorySpec(in_shape=(2, 3, 3), policy_dim=12, vocab_size=10, width=15, heads=4))
        with self.assertRaises(ValueError):
            HistoryTransformerPV(HistorySpec(in_shape=(2, 3, 3), policy_dim=12, vocab_size=1, history_len=2, width=16, heads=2))


if __name__ == "__main__":
    unittest.main()
