"""adaptive_curriculum.py の配分・被覆・平滑化・停止規則を、小さな合成データで検査する unittest。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import adaptive_curriculum as ac  # noqa: E402

# 検査用の設定。値は合成データ用の固定値で、実データの最適値ではない。
WEIGHTS = {"validation_weakness": 0.4, "league_matchup": 0.3, "uncertainty": 0.2, "forgetting": 0.1}


# {
#   "責務": {"make_config": "検査用の CurriculumConfig を、上書きしたい項目だけ変えて作る"},
#   "処理": ["既定の検査値を作り、引数で渡された項目を差し替える"],
#   "引数": {"overrides": "差し替える項目名と値の対応"},
#   "戻り値": {"config": "CurriculumConfig"}
# }
def make_config(**overrides: object) -> ac.CurriculumConfig:
    values = {
        "weights": dict(WEIGHTS),
        "temperature": 0.5,
        "floor": 0.05,
        "audit": 0.1,
        "smoothing": 0.5,
        "patience": 3,
        "min_delta": 0.01,
        "max_batches": 100,
    }
    values.update(overrides)
    return ac.CurriculumConfig(**values)  # type: ignore[arg-type]


# {
#   "責務": {"signals": "源 1 つ分の信号を、同じ値で 4 種そろえて作る"},
#   "処理": ["信号名ごとに値を入れた辞書を返す"],
#   "引数": {"value": "全信号に入れる値（0 から 1）", "overrides": "差し替える信号名と値"},
#   "戻り値": {"signals": "信号名から値への辞書"}
# }
def signals(value: float = 0.0, **overrides: float) -> dict:
    out = {name: value for name in ac.SIGNAL_NAMES}
    out.update(overrides)
    return out


class CurriculumConfigTest(unittest.TestCase):
    # {
    #   "責務": {"test_rejects_bad_values": "範囲外の設定値が例外になることを検査する"},
    #   "処理": ["重みの欠け・温度 0・被覆と監査の合計超過を与え、例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_rejects_bad_values(self) -> None:
        with self.assertRaises(ac.CurriculumError):
            make_config(weights={"validation_weakness": 1.0})
        with self.assertRaises(ac.CurriculumError):
            make_config(temperature=0.0)
        with self.assertRaises(ac.CurriculumError):
            make_config(smoothing=0.0)
        with self.assertRaises(ac.CurriculumError):
            make_config(max_batches=0)

    # {
    #   "責務": {"test_floor_and_audit_budget_checked_at_target": "源数に対して被覆と監査の合計が 1 を超えると目標の作成で失敗することを検査する"},
    #   "処理": ["源 3 つで floor 0.4 を与え、target_distribution の例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_floor_and_audit_budget_checked_at_target(self) -> None:
        config = make_config(floor=0.4, audit=0.1)
        with self.assertRaises(ac.CurriculumError):
            ac.target_distribution({"a": 0.0, "b": 0.0, "c": 0.0}, config)


class SourceScoreTest(unittest.TestCase):
    # {
    #   "責務": {"test_weighted_average": "信号の重み付き平均が期待値になることを検査する"},
    #   "処理": ["validation_weakness だけ 1 の源のスコアが、その重み 0.4 を全重み 1.0 で割った値になるか確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_weighted_average(self) -> None:
        config = make_config()
        score = ac.source_score(signals(0.0, validation_weakness=1.0), config)
        self.assertAlmostEqual(score, 0.4)

    # {
    #   "責務": {"test_missing_signal_raises": "欠けた信号や範囲外の信号を既定値で埋めず、例外にすることを検査する"},
    #   "処理": ["forgetting を欠いた辞書と値 1.5 の辞書で例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_missing_signal_raises(self) -> None:
        config = make_config()
        partial = {k: 0.0 for k in ac.SIGNAL_NAMES if k != "forgetting"}
        with self.assertRaises(ac.CurriculumError):
            ac.source_score(partial, config)
        with self.assertRaises(ac.CurriculumError):
            ac.source_score(signals(1.5), config)


class TargetDistributionTest(unittest.TestCase):
    # {
    #   "責務": {"test_weak_source_gets_more_but_floor_holds": "弱点の大きい源の割合が増え、どの源も被覆と監査の下限を下回らないことを検査する"},
    #   "処理": [
    #     "源 A だけ信号を最大にし、合計が 1 になることを確かめる",
    #     "A の割合が他より大きく、B・C が下限 floor + audit / N 以上であることを確かめる"
    #   ],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_weak_source_gets_more_but_floor_holds(self) -> None:
        config = make_config()
        scores = {"A": 1.0, "B": 0.0, "C": 0.0}
        target = ac.target_distribution(scores, config)
        self.assertAlmostEqual(sum(target.values()), 1.0)
        lower = config.floor + config.audit / 3
        self.assertGreater(target["A"], target["B"])
        self.assertGreaterEqual(target["B"], lower - 1e-9)
        self.assertGreaterEqual(target["C"], lower - 1e-9)

    # {
    #   "責務": {"test_zero_signal_is_uniform": "信号が全て 0 なら、配分が一様になることを検査する（無作為監査の質量だけが残る）"},
    #   "処理": ["3 源の全スコアを 0 にし、割合が全て等しいことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_zero_signal_is_uniform(self) -> None:
        config = make_config(audit=0.3, floor=0.0)
        target = ac.target_distribution({"A": 0.0, "B": 0.0, "C": 0.0}, config)
        for value in target.values():
            self.assertAlmostEqual(value, 1.0 / 3.0)

    # {
    #   "責務": {"test_transient_spike_does_not_starve_others": "一時的な弱点が 1 回出ても、他の源が下限を割らないことを検査する"},
    #   "処理": ["温度を小さくして spike を与え、他源の割合が下限以上であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_transient_spike_does_not_starve_others(self) -> None:
        config = make_config(temperature=0.05, floor=0.1, audit=0.1)
        target = ac.target_distribution({"spike": 1.0, "x": 0.0, "y": 0.0, "z": 0.0}, config)
        lower = config.floor + config.audit / 4
        for name in ("x", "y", "z"):
            self.assertGreaterEqual(target[name], lower - 1e-9)


class NextDistributionTest(unittest.TestCase):
    # {
    #   "責務": {"test_smoothing_moves_halfway": "前回配分から目標へ β の割合だけ寄ることを検査する"},
    #   "処理": ["前回を一様、目標を全源 0 信号の一様にして、結果が一様のままであることを確かめる（同じ点は動かない）"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_smoothing_keeps_fixed_point(self) -> None:
        config = make_config(floor=0.0, audit=0.3)
        uniform = {"A": 1 / 3, "B": 1 / 3, "C": 1 / 3}
        sig = {k: signals(0.0) for k in uniform}
        result = ac.next_distribution(sig, config, previous=uniform)
        for k in uniform:
            self.assertAlmostEqual(result[k], 1 / 3)

    # {
    #   "責務": {"test_smoothing_limits_step": "1 回の変化量が β に比例して抑えられることを検査する"},
    #   "処理": ["前回を一様、A だけ強い信号を与え、A の増分が無平滑の目標より小さいことを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_smoothing_limits_step(self) -> None:
        config = make_config(floor=0.05, audit=0.1, smoothing=0.25)
        uniform = {"A": 1 / 3, "B": 1 / 3, "C": 1 / 3}
        sig = {"A": signals(0.0, validation_weakness=1.0), "B": signals(0.0), "C": signals(0.0)}
        target = ac.next_distribution(sig, config)
        step = ac.next_distribution(sig, config, previous=uniform)
        self.assertAlmostEqual(step["A"] - uniform["A"], 0.25 * (target["A"] - uniform["A"]))
        self.assertAlmostEqual(sum(step.values()), 1.0)

    # {
    #   "責務": {"test_previous_must_respect_floor_and_sources": "前回配分が下限未満、または源の集合が違うと例外になることを検査する"},
    #   "処理": ["下限を割る前回配分と、源名の違う前回配分で例外を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_previous_must_respect_floor_and_sources(self) -> None:
        config = make_config(floor=0.2, audit=0.0)
        sig = {k: signals(0.0) for k in ("A", "B")}
        with self.assertRaises(ac.CurriculumError):
            ac.next_distribution(sig, config, previous={"A": 0.1, "B": 0.9})
        with self.assertRaises(ac.CurriculumError):
            ac.next_distribution(sig, config, previous={"A": 0.5, "C": 0.5})


class BatchCountsTest(unittest.TestCase):
    # {
    #   "責務": {"test_counts_sum_and_floor": "batch の行数が合計 batch_size になり、各源が下限の行数以上になることを検査する"},
    #   "処理": ["割合 0.5, 0.3, 0.2 と batch 10 で合計と下限を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_counts_sum_and_floor(self) -> None:
        dist = {"A": 0.5, "B": 0.3, "C": 0.2}
        counts = ac.batch_counts(dist, 10)
        self.assertEqual(sum(counts.values()), 10)
        self.assertEqual(counts, {"A": 5, "B": 3, "C": 2})

    # {
    #   "責務": {"test_tie_break_by_source_order": "小数部が同点のとき、源の並び順で余りを配ることを検査する"},
    #   "処理": ["3 源が等しい割合で batch 4 のとき、先頭の源へ余りが入ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_tie_break_by_source_order(self) -> None:
        counts = ac.batch_counts({"A": 1 / 3, "B": 1 / 3, "C": 1 / 3}, 4)
        self.assertEqual(counts, {"A": 2, "B": 1, "C": 1})

    # {
    #   "責務": {"test_long_run_keeps_coverage": "合成データで配分を多数回動かしても、毎回どの源も最低行数を下回らないことを検査する"},
    #   "処理": [
    #     "信号の強い源を 3 源の間で入れ替えながら 60 回の配分を作る",
    #     "各回で、全源の割合が下限以上で、batch 64 の行数が floor(下限 * 64) 以上であることを確かめる"
    #   ],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_long_run_keeps_coverage(self) -> None:
        config = make_config(floor=0.05, audit=0.1, temperature=0.1, smoothing=0.5)
        names = ("A", "B", "C")
        prev = None
        lower = config.floor + config.audit / 3
        for step in range(60):
            hot = names[(step // 5) % 3]
            sig = {k: signals(0.0, validation_weakness=1.0 if k == hot else 0.0) for k in names}
            prev = ac.next_distribution(sig, config, previous=prev)
            for k in names:
                self.assertGreaterEqual(prev[k], config.floor - 1e-9)
            counts = ac.batch_counts(prev, 64)
            self.assertEqual(sum(counts.values()), 64)
            for k in names:
                self.assertGreaterEqual(counts[k], math.floor(lower * 64))


class ShouldStopTest(unittest.TestCase):
    # {
    #   "責務": {"test_stops_at_max_batches": "batch 数が上限に達したら止めることを検査する"},
    #   "処理": ["max_batches 5 で batches_done 5 のとき、理由が max_batches になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_stops_at_max_batches(self) -> None:
        config = make_config(max_batches=5)
        self.assertEqual(ac.should_stop([0.1], 5, config), "max_batches")

    # {
    #   "責務": {"test_stops_without_improvement": "固定ベンチマークが patience 回改善しなければ止めることを検査する"},
    #   "処理": ["patience 3 で、最良の後に改善のない 3 回の履歴を与え、no_improvement になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_stops_without_improvement(self) -> None:
        config = make_config(patience=3, min_delta=0.01)
        self.assertEqual(ac.should_stop([0.5, 0.6, 0.6, 0.6, 0.6], 4, config), "no_improvement")

    # {
    #   "責務": {"test_continues_when_improving": "改善が続く間、あるいは履歴が短い間は止めないことを検査する"},
    #   "処理": ["改善する履歴と短い履歴で None が返ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_continues_when_improving(self) -> None:
        config = make_config(patience=3, min_delta=0.01)
        self.assertIsNone(ac.should_stop([0.1, 0.2, 0.3, 0.4, 0.5], 4, config))
        self.assertIsNone(ac.should_stop([0.1, 0.1], 2, config))


if __name__ == "__main__":
    unittest.main()
