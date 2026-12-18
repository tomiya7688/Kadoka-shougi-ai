"""curriculum.py・regression.py・gate.py・metrics.py・loop.py の検査（学習の周期、忘却、昇格判定）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import curriculum  # noqa: E402
import gate  # noqa: E402
import loop  # noqa: E402
import metrics  # noqa: E402
import regression  # noqa: E402
from manifest import DEFAULT_SETTINGS, GATE_SETS  # noqa: E402


def start_state() -> curriculum.CurriculumState:
    """既定の比率と難易度 3 の初期状態を返す。"""
    return curriculum.CurriculumState(difficulty=3, mix=dict(DEFAULT_SETTINGS["curriculum_mix"]))


class CurriculumTest(unittest.TestCase):
    """学習バッチの比率と、難易度の自動調整を試す。"""

    # バッチの件数の合計は、常にバッチの大きさに一致する。
    def test_split_batch_sums_to_size(self) -> None:
        for size in (1, 7, 64, 101):
            counts = curriculum.split_batch(size, DEFAULT_SETTINGS["curriculum_mix"])
            self.assertEqual(sum(counts.values()), size)

    # 成功率が高いと難易度が上がり、通常の再生は下限を下回らない。
    def test_success_raises_difficulty_and_keeps_replay_floor(self) -> None:
        state = start_state()
        for _ in range(20):
            state = curriculum.adjust_curriculum(state, 0.95)
        self.assertEqual(state.difficulty, curriculum.MAX_DIFFICULTY)
        self.assertGreaterEqual(state.mix["general_replay"], DEFAULT_SETTINGS["general_replay_min"] - 1e-9)

    # 成功率が低いと難易度が下がり、通常の再生の比率が増える。
    def test_failure_lowers_difficulty(self) -> None:
        state = curriculum.adjust_curriculum(start_state(), 0.0)
        self.assertEqual(state.difficulty, 2)
        self.assertGreater(state.mix["general_replay"], DEFAULT_SETTINGS["curriculum_mix"]["general_replay"])

    # 区分が足りない、または比率が負の場合は拒否する。
    def test_bad_mix_rejected(self) -> None:
        with self.assertRaises(curriculum.CurriculumError):
            curriculum.normalize_mix({"general_replay": 1.0})
        bad = dict(DEFAULT_SETTINGS["curriculum_mix"])
        bad["random_audit"] = -0.1
        with self.assertRaises(curriculum.CurriculumError):
            curriculum.normalize_mix(bad)


class RegressionSuiteTest(unittest.TestCase):
    """回帰集合（Hall of Fame）と、再発の検出を試す。"""

    # 克服済みの失敗が再発すると reopened になり、再発回数が増える。
    def test_reopen_detected_and_counted(self) -> None:
        suite = regression.RegressionSuite()
        suite.add_resolved("f-1")
        self.assertEqual(suite.check({"f-1": False}), ["f-1"])
        self.assertEqual(suite.status("f-1"), "reopened")
        self.assertEqual(suite.sampling_weights()["f-1"], 2.0)

    # 再発した失敗が正しく指せたら resolved に戻り、Hall of Fame には残る。
    def test_recovery_keeps_hall_of_fame(self) -> None:
        suite = regression.RegressionSuite()
        suite.add_resolved("f-2")
        suite.check({"f-2": False})
        self.assertEqual(suite.check({"f-2": True}), [])
        self.assertEqual(suite.status("f-2"), "resolved")
        self.assertEqual(suite.hall_of_fame(), ["f-2"])

    # 登録されていない失敗の結果は拒否する（打ち間違いを隠さない）。
    def test_unknown_failure_rejected(self) -> None:
        suite = regression.RegressionSuite()
        with self.assertRaises(regression.RegressionError):
            suite.check({"missing": True})

    # 定期ベンチマークは周期の倍数で、0 では行わない。
    def test_benchmark_due(self) -> None:
        period = DEFAULT_SETTINGS["benchmark_period"]
        self.assertFalse(regression.benchmark_due(0))
        self.assertTrue(regression.benchmark_due(period))
        self.assertFalse(regression.benchmark_due(period + 1))


def full_results(**overrides: float) -> list[gate.SetResult]:
    """5 つの集合が基準と同じ（改善なし）の結果を作り、指定の集合だけ書き換える。"""
    values = {name: (0.5, 0.5) for name in GATE_SETS}
    for name, (candidate, baseline) in overrides.items():
        values[name] = (candidate, baseline)
    return [gate.SetResult(name=name, candidate=c, baseline=b) for name, (c, b) in values.items()]


class GateTest(unittest.TestCase):
    """held-out の改善、5 集合の悪化、A/B、判定不能の扱いを試す。"""

    # 集合が 1 つでも欠ければ、判定不能として昇格しない。
    def test_missing_set_is_undetermined(self) -> None:
        verdict = gate.promotion_decision(full_results()[:-1])
        self.assertEqual(verdict["decision"], "reject")
        self.assertIn("判定不能", verdict["reasons"][0])

    # 訓練の難例だけ改善しても、held-out が改善しなければ昇格しない。
    def test_training_only_gain_rejected(self) -> None:
        verdict = gate.promotion_decision(full_results(training_adversarial=(0.9, 0.5)))
        self.assertEqual(verdict["decision"], "reject")

    # 通常の League が悪化すると、他が改善しても昇格しない。
    def test_normal_league_regression_rejected(self) -> None:
        verdict = gate.promotion_decision(
            full_results(heldout_mutation=(0.7, 0.5), normal_league=(0.4, 0.5)),
            ab=gate.ABResult(candidate_wins=150, draws=0, games=200, candidate_compute=1.0, baseline_compute=1.0),
        )
        self.assertEqual(verdict["decision"], "reject")

    # 全条件を満たすと昇格する。
    def test_all_conditions_promote(self) -> None:
        verdict = gate.promotion_decision(
            full_results(heldout_mutation=(0.7, 0.5)),
            ab=gate.ABResult(candidate_wins=150, draws=0, games=200, candidate_compute=1.0, baseline_compute=1.0),
        )
        self.assertEqual(verdict["decision"], "promote")

    # 計算量が一致しない A/B は不採用。対局数が足りなくても不採用。
    def test_ab_compute_and_games(self) -> None:
        mismatch = gate.same_compute_ab(gate.ABResult(150, 0, 200, 1.0, 2.0))
        self.assertEqual(mismatch["decision"], "reject")
        short = gate.same_compute_ab(gate.ABResult(5, 0, 5, 1.0, 1.0))
        self.assertEqual(short["decision"], "reject")

    # 引き分けは 0.5 勝ちとして数える。
    def test_draws_count_half(self) -> None:
        # 90 勝 20 分は得点率 0.5 で、下限 0.55 に届かない。
        self.assertEqual(gate.same_compute_ab(gate.ABResult(90, 20, 200, 1.0, 1.0))["decision"], "reject")
        # 100 勝 20 分は得点率 0.6 で、採用になる。
        self.assertEqual(gate.same_compute_ab(gate.ABResult(100, 20, 200, 1.0, 1.0))["decision"], "accept")

    # 勝ちと引き分けの合計が対局数を超えると拒否する。
    def test_inconsistent_counts_rejected(self) -> None:
        with self.assertRaises(gate.GateError):
            gate.same_compute_ab(gate.ABResult(150, 100, 200, 1.0, 1.0))


class MetricsTest(unittest.TestCase):
    """評価指標の判定できない場合（分母が 0）を試す。"""

    # 再発率は克服済みのクラスタに属する割合。新しい失敗が無ければ None。
    def test_recurrence_rate(self) -> None:
        self.assertEqual(metrics.recurrence_rate(["a", "b"], {"a"}), 0.5)
        self.assertIsNone(metrics.recurrence_rate([], {"a"}))

    # 高確信の誤り率は、高確信の標本だけで求める。標本が無ければ None。
    def test_high_confidence_error_rate(self) -> None:
        self.assertEqual(metrics.high_confidence_error_rate([(0.9, True), (0.95, False), (0.1, True)]), 0.5)
        self.assertIsNone(metrics.high_confidence_error_rate([(0.1, True)]))

    # 克服が 0 件のとき、克服 1 件あたりの計算量は判定しない。
    def test_compute_per_fixed_requires_fixes(self) -> None:
        self.assertIsNone(metrics.compute_per_fixed_weakness(10.0, 0))
        self.assertEqual(metrics.compute_per_fixed_weakness(10.0, 4), 2.5)


class FocusedLoopTest(unittest.TestCase):
    """1 周期の採否（克服できない、League を悪化させる、採用）を試す。"""

    # 学習の関数を作る（件数の合計を確認できるように記録する）。
    def run_cycle(self, before: float, after: float, league: float):
        seen: dict[str, int] = {}

        def train(counts):
            seen.update(counts)
            return "ckpt-1", 12.5

        return loop.run_focused_cycle(
            cycle=1,
            state=start_state(),
            failure_rate_before=before,
            hypothesis="horizon の見落とし",
            change="敵対例を追加",
            train=train,
            retest=lambda ckpt: after,
            league_win_rate=lambda ckpt: league,
            batch_size=50,
        ), seen

    # 失敗率が下がり League を悪化させなければ採用し、checkpoint を残す。
    def test_accept_when_fixed_and_league_safe(self) -> None:
        result, seen = self.run_cycle(0.5, 0.2, 0.6)
        self.assertEqual(result.evidence.decision, "accept")
        self.assertEqual(result.checkpoint, "ckpt-1")
        self.assertEqual(sum(seen.values()), 50)
        self.assertEqual(result.evidence.compute_spent, 12.5)

    # 失敗率が下がらなければ採らない（克服できなかった）。
    def test_reject_when_not_fixed(self) -> None:
        result, _ = self.run_cycle(0.5, 0.5, 0.6)
        self.assertEqual(result.evidence.decision, "reject")
        self.assertIsNone(result.checkpoint)

    # League 勝率が下限未満なら、失敗が直っても採らない。
    def test_reject_when_league_worse(self) -> None:
        result, _ = self.run_cycle(0.5, 0.1, 0.4)
        self.assertEqual(result.evidence.decision, "reject")
        self.assertIn("League", result.evidence.reason)

    # 範囲外の失敗率、空の見立ては拒否する。
    def test_bad_input_rejected(self) -> None:
        with self.assertRaises(loop.LoopError):
            loop.run_focused_cycle(0, start_state(), 1.5, "h", "c", lambda c: ("x", 0.0), lambda c: 0.0, lambda c: 0.5)
        with self.assertRaises(loop.LoopError):
            loop.run_focused_cycle(0, start_state(), 0.5, " ", "c", lambda c: ("x", 0.0), lambda c: 0.0, lambda c: 0.5)


if __name__ == "__main__":
    unittest.main()
