"""砂漠のおてんば姫の継続改善 loop と benchmark 集計を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/sabaku を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "sabaku"))

import benchmark_runner  # noqa: E402
import continuous_loop  # noqa: E402


# {
#   "責務": {"stats": "採否判定用の統計 dict を作る"},
#   "処理": ["局数と勝ち数、危険手の数を埋める"],
#   "引数": {"games": "局数", "wins": "勝ち数"},
#   "戻り値": {"stats": "adoption_gate が読む統計 dict"},
#   "エラー": {}
# }
def stats(games: int, wins: int) -> dict:
    return {
        "games": games,
        "a_win": wins,
        "time_forfeit_loss": 0,
        "danger_moves": 100,
        "danger_flagged": 0,
    }


class ContinuousLoopTest(unittest.TestCase):
    # {
    #   "責務": {"test_skips_when_not_triggered": "契機が無い時は学習を呼ばず skipped を返す"},
    #   "処理": ["every_n が未達の局数で run_cycle を呼ぶ", "train と evaluate が呼ばれないことを確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_skips_when_not_triggered(self) -> None:
        called = []
        record = continuous_loop.run_cycle(
            5, 0, 10, "v1", lambda: called.append("train"), None, "win_rate", "0.01", 10
        )
        self.assertEqual(record["decision"], "skipped")
        self.assertEqual(called, [])
        self.assertEqual(record["promoted_version"], "v1")

    # {
    #   "責務": {"test_adopts_candidate_when_gain_is_enough": "改善量が足りる時は候補版を採用する"},
    #   "処理": ["勝率が 0.5 から 0.7 になる統計を渡す", "採用と promoted_version の更新を確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_adopts_candidate_when_gain_is_enough(self) -> None:
        record = continuous_loop.run_cycle(
            20,
            0,
            10,
            "v1",
            lambda: "v2",
            lambda version: (stats(20, 10), stats(20, 14)),
            "win_rate",
            "0.1",
            10,
        )
        self.assertEqual(record["decision"], "adopt")
        self.assertEqual(record["promoted_version"], "v2")
        self.assertEqual(record["exit_code"], 0)

    # {
    #   "責務": {"test_keeps_current_when_undetermined": "局数が足りない時は採用せず現在の版を残す"},
    #   "処理": ["局数 3 の統計で run_cycle を呼ぶ", "undetermined と現在の版の維持を確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_keeps_current_when_undetermined(self) -> None:
        record = continuous_loop.run_cycle(
            20,
            0,
            10,
            "v1",
            lambda: "v2",
            lambda version: (stats(3, 1), stats(3, 3)),
            "win_rate",
            "0.1",
            10,
        )
        self.assertEqual(record["decision"], "undetermined")
        self.assertEqual(record["promoted_version"], "v1")


class BenchmarkRunnerTest(unittest.TestCase):
    # {
    #   "責務": {"test_matrix_and_robustness": "相手ごとの勝率と robustness を集計する"},
    #   "処理": ["相手ごとに結果が違う play_game を渡す", "勝率・robustness・近似値を確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_matrix_and_robustness(self) -> None:
        def play(opponent: str, index: int) -> float:
            return 0.0 if opponent == "random" else 1.0

        report = benchmark_runner.run_benchmark(2, play, {"same_compute": "true"})
        self.assertEqual(report["matchup_matrix"]["classical"]["win_rate"], 1.0)
        self.assertEqual(report["matchup_matrix"]["random"]["win_rate"], 0.0)
        self.assertEqual(report["robustness"], 0.0)
        self.assertEqual(report["approx_best_response_score"], 1.0)
        self.assertIsNone(report["elo"])

    # {
    #   "責務": {"test_split_quota_sums_to_total": "別 quota への分配が総数と一致し、余りを小数部の大きい順に配る"},
    #   "処理": ["0.5・0.2・0.3 で 10 局に分ける", "0.34・0.33・0.33 で 10 局に分ける（余り1局）", "合計が一致することを確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_split_quota_sums_to_total(self) -> None:
        counts = benchmark_runner.split_quota(
            10, {"self_play": 0.5, "old_generation": 0.2, "heterogeneous": 0.3}
        )
        self.assertEqual(
            counts, {"self_play": 5, "old_generation": 2, "heterogeneous": 3}
        )
        counts = benchmark_runner.split_quota(
            10, {"self_play": 0.34, "old_generation": 0.33, "heterogeneous": 0.33}
        )
        self.assertEqual(sum(counts.values()), 10)
        self.assertEqual(counts["self_play"], 4)

    # {
    #   "責務": {"test_split_quota_rejects_bad_input": "key の不一致・割合の合計が1でない・総数が不正な時に拒否する"},
    #   "処理": ["key が足りない時", "合計が0.9の時", "総数が負の時を順に呼ぶ"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_split_quota_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            benchmark_runner.split_quota(10, {"self_play": 1.0})
        with self.assertRaises(ValueError):
            benchmark_runner.split_quota(
                10, {"self_play": 0.5, "old_generation": 0.2, "heterogeneous": 0.2}
            )
        with self.assertRaises(ValueError):
            benchmark_runner.split_quota(
                -1, {"self_play": 0.5, "old_generation": 0.2, "heterogeneous": 0.3}
            )

    # {
    #   "責務": {"test_worst_population_gate": "最悪の相手層の低下が許容値を超えると不合格になる"},
    #   "処理": ["random だけが 0.2 下がる候補を、許容 0.1 で判定する", "許容 0.3 では合格することを確認する", "相手集合が違う時は例外にする"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_worst_population_gate(self) -> None:
        def report(random_rate: float) -> dict:
            matrix = {
                name: {"games": 2, "win_rate": 0.6}
                for name in benchmark_runner.OPPONENT_CLASSES
            }
            matrix["random"] = {"games": 2, "win_rate": random_rate}
            return {"matchup_matrix": matrix}

        gate = benchmark_runner.worst_population_gate(report(0.9), report(0.7), 0.1)[
            "gate"
        ]
        self.assertFalse(gate["pass"])
        self.assertEqual(gate["worst_opponent"], "random")
        self.assertAlmostEqual(gate["worst_drop"], 0.2)
        self.assertTrue(
            benchmark_runner.worst_population_gate(report(0.9), report(0.7), 0.3)[
                "gate"
            ]["pass"]
        )
        with self.assertRaises(ValueError):
            benchmark_runner.worst_population_gate(
                report(0.9), {"matchup_matrix": {}}, 0.1
            )

    # {
    #   "責務": {"test_population_gate_downgrades_adoption": "統計上は採用でも最悪の相手層で退行すれば reject にする"},
    #   "処理": ["勝率が 0.5 から 0.7 になる統計を渡す", "random が 0.9 から 0.5 に下がる report を渡す", "decision が reject、population_gate が不合格を確認する"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_population_gate_downgrades_adoption(self) -> None:
        def report(random_rate: float) -> dict:
            matrix = {
                name: {"games": 2, "win_rate": 0.6}
                for name in benchmark_runner.OPPONENT_CLASSES
            }
            matrix["random"] = {"games": 2, "win_rate": random_rate}
            return {"matchup_matrix": matrix}

        result, exit_code = continuous_loop.decide_with_population_gate(
            "win_rate",
            "0.01",
            10,
            stats(20, 10),
            stats(20, 14),
            report(0.9),
            report(0.5),
            0.1,
        )
        self.assertEqual(result["decision"], "reject")
        self.assertFalse(result["population_gate"]["pass"])
        self.assertEqual(exit_code, 1)

    # {
    #   "責務": {"test_rejects_bad_input":"compute 不一致・対局数不正・許可外の結果を拒否する"},
    #   "処理": ["same_compute が false の時", "games_per_opponent が 0 の時", "結果が 0.3 の時を順に呼ぶ"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            benchmark_runner.run_benchmark(
                1, lambda o, i: 1.0, {"same_compute": "false"}
            )
        with self.assertRaises(ValueError):
            benchmark_runner.run_benchmark(
                0, lambda o, i: 1.0, {"same_compute": "true"}
            )
        with self.assertRaises(ValueError):
            benchmark_runner.run_benchmark(
                1, lambda o, i: 0.3, {"same_compute": "true"}
            )


if __name__ == "__main__":
    unittest.main()
