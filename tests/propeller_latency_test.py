"""山の上のプロペラスライム（Issue #399）の batch-1 推論時間の計測と統計の単体試験。

確かめること: 中央値・平均・p95（最近傍順位法）と eval/s、空や負の標本の拒否、
偽の時計で計測値が決まること、warmup が記録に入らないこと、学習状態が戻ること。
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

from torch import nn  # noqa: E402

from learning_core.propeller_latency import latency_stats, measure_batch1_latency  # noqa: E402


# {
#   "責務": {"_FakeClock": "呼ばれるたびに決まった秒を返す偽の時計"},
#   "フィールド": {"ticks": "返す秒の列", "calls": "呼ばれた回数"}
# }
class _FakeClock:
    # {"責務": {"__init__": "返す秒の列を持つ"}, "処理": ["列と呼び出し回数を初期化する"], "引数": {"ticks": "秒の列"}, "戻り値": []}
    def __init__(self, ticks) -> None:
        self.ticks = list(ticks)
        self.calls = 0

    # {"責務": {"__call__": "次の秒を返す"}, "処理": ["呼び出し回数を増やし、列の次の値を返す"], "引数": {}, "戻り値": {"t": "秒"}}
    def __call__(self) -> float:
        value = self.ticks[self.calls]
        self.calls += 1
        return value


class PropellerLatencyTest(unittest.TestCase):
    # {"責務": {"test_latency_stats_basic": "中央値・平均・p95・eval/s を確かめる"}, "処理": ["奇数個と偶数個の標本で中央値を見る", "20 個の標本で p95 の順位を見る"], "引数": {}, "戻り値": []}
    def test_latency_stats_basic(self) -> None:
        odd = latency_stats([3.0, 1.0, 2.0])
        self.assertAlmostEqual(odd["median_ms"], 2.0)
        self.assertAlmostEqual(odd["mean_ms"], 2.0)
        self.assertAlmostEqual(odd["eval_per_s"], 500.0)

        even = latency_stats([4.0, 1.0, 3.0, 2.0])
        self.assertAlmostEqual(even["median_ms"], 2.5)

        twenty = latency_stats([float(i) for i in range(1, 21)])
        # 20 個の 95% 順位は 19 番目（値は 19）
        self.assertAlmostEqual(twenty["p95_ms"], 19.0)

    # {"責務": {"test_latency_stats_rejects_bad_input": "空と負の標本を拒否する"}, "処理": ["空の列と負の値で ValueError を確かめる"], "引数": {}, "戻り値": []}
    def test_latency_stats_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            latency_stats([])
        with self.assertRaises(ValueError):
            latency_stats([1.0, -0.5])

    # {"責務": {"test_latency_stats_zero_mean_has_no_rate": "平均が 0 のとき eval/s を作らない"}, "処理": ["全部 0 の標本で eval_per_s が None になることを確かめる"], "引数": {}, "戻り値": []}
    def test_latency_stats_zero_mean_has_no_rate(self) -> None:
        stats = latency_stats([0.0, 0.0])
        self.assertIsNone(stats["eval_per_s"])

    # {"責務": {"test_measure_uses_injected_clock": "偽の時計で計測値が決まり、warmup は記録されないことを確かめる"}, "処理": ["warmup 1 回・repeat 2 回で時計の呼び出し回数を見る", "差分から ms の列を確かめる"], "引数": {}, "戻り値": []}
    def test_measure_uses_injected_clock(self) -> None:
        model = nn.Linear(4, 2)
        # 1 回目の計測は 0.000 → 0.002 秒（2 ms）、2 回目は 1.000 → 1.005 秒（5 ms）
        clock = _FakeClock([0.000, 0.002, 1.000, 1.005])
        samples = measure_batch1_latency(model, 4, warmup=1, repeat=2, clock=clock)
        self.assertEqual(clock.calls, 4)
        self.assertAlmostEqual(samples[0], 2.0)
        self.assertAlmostEqual(samples[1], 5.0)

    # {"責務": {"test_measure_calls_sync_around_each_run": "同期関数が計測ごとに前後で呼ばれることを確かめる"}, "処理": ["sync の呼び出し回数を数える", "warmup は同期を呼ばない前提で repeat の 2 倍を確かめる"], "引数": {}, "戻り値": []}
    def test_measure_calls_sync_around_each_run(self) -> None:
        model = nn.Linear(4, 2)
        counter = {"n": 0}

        # {"責務": {"sync": "同期の呼び出し回数を増やす"}, "処理": ["カウンタを 1 増やす"], "引数": {}, "戻り値": []}
        def sync() -> None:
            counter["n"] += 1

        clock = _FakeClock([0.0, 0.001, 0.0, 0.001, 0.0, 0.001])
        measure_batch1_latency(model, 4, warmup=2, repeat=3, clock=clock, sync=sync)
        self.assertEqual(counter["n"], 6)

    # {"責務": {"test_measure_restores_training_mode": "計測後に学習状態が元に戻ることを確かめる"}, "処理": ["学習状態の model を計測し、train 状態を見る"], "引数": {}, "戻り値": []}
    def test_measure_restores_training_mode(self) -> None:
        model = nn.Linear(4, 2)
        model.train()
        measure_batch1_latency(model, 4, warmup=0, repeat=1, clock=_FakeClock([0.0, 0.0]))
        self.assertTrue(model.training)

    # {"責務": {"test_measure_rejects_bad_counts": "warmup の負と repeat の 0 を拒否する"}, "処理": ["不正な回数で ValueError を確かめる"], "引数": {}, "戻り値": []}
    def test_measure_rejects_bad_counts(self) -> None:
        model = nn.Linear(4, 2)
        with self.assertRaises(ValueError):
            measure_batch1_latency(model, 4, warmup=-1, repeat=1)
        with self.assertRaises(ValueError):
            measure_batch1_latency(model, 4, warmup=0, repeat=0)


if __name__ == "__main__":
    unittest.main()
