"""魔女ヒヒル（Issue #402）の評価部品の単体テスト。

長距離課題の採点・差分、Rating の記録の検査、ablation の参加者名、遅延計測の形を確かめる。
"""

import sys
import unittest
from pathlib import Path

import torch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from learning_core.hybrid_eval import (  # noqa: E402
    LongRangeCase,
    RatingRecord,
    ablation_spec,
    long_range_delta,
    measure_latency,
    score_long_range,
)
from learning_core.hybrid_models import HybridSpec, build_hybrid  # noqa: E402

IN_SHAPE = (6, 9, 9)


def _small(**kwargs) -> HybridSpec:
    # テストを速くするための小さな設定。既定値は本体の HybridSpec 側
    base = dict(in_shape=IN_SHAPE, policy_dim=10, cnn_blocks=1, dim=16, attn_layers=1, heads=2)
    base.update(kwargs)
    return HybridSpec(**base)


def _case(case_id: str, category: str = "long_line") -> LongRangeCase:
    return LongRangeCase(case_id=case_id, category=category, sfen="dummy-sfen", expected_moves=("7g7f", "2g2f"))


class LongRangeScoreTest(unittest.TestCase):
    # {"責務": {"test_scores_by_category": "正答率を全体と分類ごとに求められることを確かめる"}, "処理": ["2 分類の課題を作る", "一部だけ正解を入れて採点する"], "引数": {}, "戻り値": []}
    def test_scores_by_category(self):
        cases = [_case("a", "long_line"), _case("b", "long_line"), _case("c", "multi_front")]
        scores = score_long_range(cases, {"a": "7g7f", "b": "1a1b", "c": "2g2f"})
        self.assertAlmostEqual(scores["total"], 2 / 3)
        self.assertAlmostEqual(scores["long_line"], 0.5)
        self.assertAlmostEqual(scores["multi_front"], 1.0)
        self.assertNotIn("opposite_wing", scores)

    # {"責務": {"test_missing_answer_is_wrong": "答えの無い課題を不正解として数えることを確かめる"}, "処理": ["答えを 1 つだけ入れて採点する"], "引数": {}, "戻り値": []}
    def test_missing_answer_is_wrong(self):
        scores = score_long_range([_case("a"), _case("b")], {"a": "7g7f"})
        self.assertAlmostEqual(scores["total"], 0.5)

    # {"責務": {"test_rejects_bad_input": "空の課題列・重複・未知の分類を拒否することを確かめる"}, "処理": ["空の列を渡す", "case_id を重複させる", "未知の分類を作る"], "引数": {}, "戻り値": []}
    def test_rejects_bad_input(self):
        with self.assertRaises(ValueError):
            score_long_range([], {})
        with self.assertRaises(ValueError):
            score_long_range([_case("a"), _case("a")], {})
        with self.assertRaises(ValueError):
            _case("a", "unknown_category")
        with self.assertRaises(ValueError):
            LongRangeCase(case_id="a", category="long_line", sfen="s", expected_moves=())


class LongRangeDeltaTest(unittest.TestCase):
    # {"責務": {"test_delta_is_difference": "キーごとの差が a - b になることを確かめる"}, "処理": ["2 つの採点の差を求める"], "引数": {}, "戻り値": []}
    def test_delta_is_difference(self):
        delta = long_range_delta({"total": 0.75, "long_line": 1.0}, {"total": 0.5, "long_line": 0.5})
        self.assertAlmostEqual(delta["total"], 0.25)
        self.assertAlmostEqual(delta["long_line"], 0.5)

    # {"責務": {"test_delta_rejects_key_mismatch": "キーの集合が違う採点の比較を拒否することを確かめる"}, "処理": ["キーの違う 2 つの採点で差を求める"], "引数": {}, "戻り値": []}
    def test_delta_rejects_key_mismatch(self):
        with self.assertRaises(ValueError):
            long_range_delta({"total": 0.5}, {"total": 0.5, "long_line": 0.5})


class RatingRecordTest(unittest.TestCase):
    # {"責務": {"test_unmeasured_rating_is_allowed": "未測定の Rating（None）を許すことを確かめる"}, "処理": ["raw の記録を rating None で作る"], "引数": {}, "戻り値": []}
    def test_unmeasured_rating_is_allowed(self):
        record = RatingRecord(model_name="hihiru_hybrid_v1", level="raw", rating=None)
        self.assertIsNone(record.rating)

    # {"責務": {"test_full_requires_conditions": "full は持ち時間と環境が無いと拒否されることを確かめる"}, "処理": ["full で持ち時間を省く", "未知の段階を作る"], "引数": {}, "戻り値": []}
    def test_full_requires_conditions(self):
        with self.assertRaises(ValueError):
            RatingRecord(model_name="hihiru_hybrid_v1", level="full", rating=1500.0)
        with self.assertRaises(ValueError):
            RatingRecord(model_name="hihiru_hybrid_v1", level="fast", rating=1500.0)
        record = RatingRecord("hihiru_hybrid_v1", "full", 1500.0, time_control="10+1", hardware="GTX1080")
        self.assertEqual(record.level, "full")


class AblationSpecTest(unittest.TestCase):
    # {"責務": {"test_ablation_modes": "参加者名が対応する mode の HybridSpec になることを確かめる"}, "処理": ["3 つの参加者名で spec を作る", "mode が対応表どおりか見る"], "引数": {}, "戻り値": []}
    def test_ablation_modes(self):
        expected = {
            "hihiru_cnn_only_v1": "cnn_only",
            "hihiru_attention_only_v1": "attention_only",
            "hihiru_hybrid_v1": "hybrid",
        }
        for name, mode in expected.items():
            spec = ablation_spec(name, IN_SHAPE, 10)
            self.assertEqual(spec.mode, mode)
            self.assertIsNotNone(build_hybrid(spec))

    # {"責務": {"test_unknown_name_rejected": "未知の参加者名を拒否することを確かめる"}, "処理": ["未知の名前で spec を作る"], "引数": {}, "戻り値": []}
    def test_unknown_name_rejected(self):
        with self.assertRaises(ValueError):
            ablation_spec("hihiru_unknown_v1", IN_SHAPE, 10)


class MeasureLatencyTest(unittest.TestCase):
    # {"責務": {"test_latency_shape": "バッチごとの平均時間と局面数が正の値で返ることを確かめる"}, "処理": ["小さなモデルを 2 つのバッチ数で計測する", "キーと値の正しさを見る"], "引数": {}, "戻り値": []}
    def test_latency_shape(self):
        torch.manual_seed(0)
        model = build_hybrid(_small(mode="cnn_only"))
        result = measure_latency(model, IN_SHAPE, batch_sizes=(1, 2), repeats=2, warmup=0)
        self.assertEqual(set(result), {1, 2})
        for stats in result.values():
            self.assertGreater(stats["mean_ms"], 0.0)
            self.assertGreater(stats["samples_per_s"], 0.0)

    # {"責務": {"test_latency_rejects_bad_args": "範囲外の引数を拒否することを確かめる"}, "処理": ["バッチ数 0 と回数 0 を渡す"], "引数": {}, "戻り値": []}
    def test_latency_rejects_bad_args(self):
        model = build_hybrid(_small(mode="hybrid"))
        with self.assertRaises(ValueError):
            measure_latency(model, IN_SHAPE, batch_sizes=(0,))
        with self.assertRaises(ValueError):
            measure_latency(model, IN_SHAPE, batch_sizes=(1,), repeats=0)


if __name__ == "__main__":
    unittest.main()
