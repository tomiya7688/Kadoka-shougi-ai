"""防御性能 Metrics v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "defense_metrics"))

import defense_metrics as dm  # noqa: E402


# {
#   "責務": {"DefenseMetricsTest": "防御性能 Metrics v1 の指標と検証を確かめる"},
#   "処理": ["空入力の既定値を確認する", "既知の対局記録で手計算の期待値と比べる", "しきい値の変更と不正入力を確認する"],
#   "補足": ["期待値は対局 3 件の手計算で書く"]
# }
class DefenseMetricsTest(unittest.TestCase):
    # {
    #   "責務": {"_known_games": "手計算用の対局記録 3 件を作る"},
    #   "処理": ["勝ち・負け・引き分けを 1 件ずつ作る", "悪化量と手数を固定する"],
    #   "戻り値": "対局記録の list",
    #   "補足": ["総手数は 3 + 2 + 4 = 9 手"]
    # }
    @staticmethod
    def _known_games() -> list[dict]:
        return [
            {"result": "win", "plies": 60, "eval_drops": [0, 350, 10]},
            {"result": "loss", "plies": 40, "eval_drops": [1200, 0]},
            {"result": "draw", "plies": 100, "eval_drops": [50, 20, 0, 0]},
        ]

    # {
    #   "責務": {"test_empty_input": "空の入力で全指標が既定値になることを確かめる"},
    #   "処理": ["defense_metrics([]) の戻り値を確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_empty_input(self) -> None:
        m = dm.defense_metrics([])
        self.assertEqual(m["n_games"], 0)
        self.assertEqual(m["major_blunder_rate"], 0.0)
        self.assertEqual(m["catastrophic_rate"], 0.0)
        self.assertIsNone(m["survival_length"])
        self.assertEqual(m["draw_rate"], 0.0)
        self.assertEqual(m["loss_rate"], 0.0)
        self.assertIsNone(m["safe_win_rate"])

    # {
    #   "責務": {"test_known_values": "既知の対局記録で 4 指標の期待値を確かめる"},
    #   "処理": ["major: 2/9（350 と 1200）", "catastrophic: 1/3（1200 の対局）", "survival: 40.0（負けの手数）", "draw: 1/3"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_known_values(self) -> None:
        m = dm.defense_metrics(self._known_games())
        self.assertEqual(m["n_games"], 3)
        self.assertAlmostEqual(m["major_blunder_rate"], 2 / 9)
        self.assertAlmostEqual(m["catastrophic_rate"], 1 / 3)
        self.assertEqual(m["survival_length"], 40.0)
        self.assertAlmostEqual(m["draw_rate"], 1 / 3)

    # {
    #   "責務": {"test_thresholds": "しきい値を変えた時の結果を確かめる"},
    #   "処理": ["major_cp=1000 で major は 1/9", "catastrophic_cp=300 で catastrophic は 2/3"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_thresholds(self) -> None:
        games = self._known_games()
        m1 = dm.defense_metrics(games, major_cp=1000)
        self.assertAlmostEqual(m1["major_blunder_rate"], 1 / 9)
        m2 = dm.defense_metrics(games, catastrophic_cp=300)
        self.assertAlmostEqual(m2["catastrophic_rate"], 2 / 3)

    # {
    #   "責務": {"test_negative_drops_clipped": "負の悪化量が 0 に丸められることを確かめる"},
    #   "処理": ["負の値だけの対局で指標が 0 になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_negative_drops_clipped(self) -> None:
        games = [{"result": "loss", "plies": 10, "eval_drops": [-500, -1]}]
        m = dm.defense_metrics(games)
        self.assertEqual(m["major_blunder_rate"], 0.0)
        self.assertEqual(m["catastrophic_rate"], 0.0)
        self.assertEqual(m["survival_length"], 10.0)

    # {
    #   "責務": {"test_zero_moves": "手が 0 件のとき major_blunder_rate が 0.0 になることを確かめる"},
    #   "処理": ["eval_drops が空の対局だけで確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_zero_moves(self) -> None:
        m = dm.defense_metrics([{"result": "draw", "plies": 0, "eval_drops": []}])
        self.assertEqual(m["major_blunder_rate"], 0.0)
        self.assertEqual(m["draw_rate"], 1.0)

    # {
    #   "責務": {"test_invalid_input": "不正な入力で ValueError が送出されることを確かめる"},
    #   "処理": ["result・plies・eval_drops・games の型と値の不正を順に試す"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_invalid_input(self) -> None:
        bad_cases = [
            "not-a-list",
            [{"result": "lose", "plies": 1, "eval_drops": []}],
            [{"result": "win", "plies": -1, "eval_drops": []}],
            [{"result": "win", "plies": 1, "eval_drops": "100"}],
            [{"result": "win", "plies": True, "eval_drops": []}],
            [{"result": "win", "plies": 1, "eval_drops": [1.5]}],
            [{"result": "win", "plies": 1}],
            ["not-a-dict"],
        ]
        for games in bad_cases:
            with self.subTest(games=games):
                with self.assertRaises(ValueError):
                    dm.defense_metrics(games)
        with self.assertRaises(ValueError):
            dm.defense_metrics([], major_cp="300")
        # 負のしきい値は全手を悪手と数えてしまうため拒否する
        with self.assertRaises(ValueError):
            dm.defense_metrics([], major_cp=-1)
        with self.assertRaises(ValueError):
            dm.defense_metrics([], catastrophic_cp=-300)
        # 0 のしきい値は許可する（悪化量は 0 以上なので全 9 手が数えられる）
        m = dm.defense_metrics(self._known_games(), major_cp=0)
        self.assertEqual(m["major_blunder_rate"], 1.0)

    # {
    #   "責務": {"test_loss_and_safe_win_rate": "敗率と安全な勝ち切り率が手計算の期待値と一致することを確かめる"},
    #   "処理": ["負け 1 件・勝ち 2 件の対局を作る", "major を含まない勝ちが 1 件であることを確認する",
    #           "勝ちが 0 件のとき safe_win_rate が None になることを確認する"],
    #   "戻り値": "なし（unittest の検査）",
    #   "補足": ["閾値は既定値 major_cp=300（仮の値、実測後に定義。#72）"]
    # }
    def test_loss_and_safe_win_rate(self) -> None:
        games = [
            {"result": "win", "plies": 50, "eval_drops": [0, 10]},
            {"result": "win", "plies": 70, "eval_drops": [400]},
            {"result": "loss", "plies": 30, "eval_drops": []},
        ]
        m = dm.defense_metrics(games)
        self.assertAlmostEqual(m["loss_rate"], 1 / 3)
        self.assertAlmostEqual(m["safe_win_rate"], 1 / 2)
        m_none = dm.defense_metrics([{"result": "loss", "plies": 5, "eval_drops": []}])
        self.assertIsNone(m_none["safe_win_rate"])
        self.assertEqual(m_none["loss_rate"], 1.0)

    # {
    #   "責務": {"test_report_contains_metric_names": "集計レポートに 4 指標の名前が含まれることを確かめる"},
    #   "処理": ["aggregate_report の文字列に指標名を探す", "不正入力でも ValueError になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_report_contains_metric_names(self) -> None:
        report = dm.aggregate_report(self._known_games())
        for name in ("major_blunder_rate", "catastrophic_rate", "survival_length", "draw_rate",
                     "loss_rate", "safe_win_rate"):
            with self.subTest(name=name):
                self.assertIn(name, report)
        self.assertIn("##", report)
        with self.assertRaises(ValueError):
            dm.aggregate_report([{"result": "x", "plies": 1, "eval_drops": []}])

    # {
    #   "責務": {"test_compare_defense_metrics": "比較の差分が手計算と一致し、None と不正入力を扱えることを確かめる"},
    #   "処理": ["既知の 2 つの指標の差を確認する", "片方が None の指標は None になることを確認する",
    #           "キーの欠落・非数値・dict でない入力で ValueError になることを確認する"],
    #   "戻り値": "なし（unittest の検査）",
    #   "補足": ["判定の閾値は含めない（仮の値、実測後に定義。#72）"]
    # }
    def test_compare_defense_metrics(self) -> None:
        base = dm.defense_metrics(self._known_games())
        cand = dm.defense_metrics(self._known_games(), major_cp=1000)
        diffs = dm.compare_defense_metrics(base, cand)
        self.assertEqual(set(diffs), set(dm.COMPARED_KEYS))
        self.assertAlmostEqual(diffs["major_blunder_rate"], 1 / 9 - 2 / 9)
        self.assertAlmostEqual(diffs["catastrophic_rate"], 0.0)
        self.assertEqual(diffs["survival_length"], 0.0)
        # 勝ちが無い側は safe_win_rate が None になり、差も None になる
        no_win = dm.defense_metrics([{"result": "loss", "plies": 5, "eval_drops": []}])
        self.assertIsNone(dm.compare_defense_metrics(base, no_win)["safe_win_rate"])
        # 負けが無い基準では survival_length が None になり、差も None になる
        no_loss = dm.defense_metrics([{"result": "win", "plies": 5, "eval_drops": []}])
        self.assertIsNone(dm.compare_defense_metrics(no_loss, base)["survival_length"])
        # 不正な入力は ValueError
        with self.assertRaises(ValueError):
            dm.compare_defense_metrics(base, "not-a-dict")
        with self.assertRaises(ValueError):
            dm.compare_defense_metrics(base, {"major_blunder_rate": 0.0})
        bad = dict(base, draw_rate=True)
        with self.assertRaises(ValueError):
            dm.compare_defense_metrics(base, bad)


if __name__ == "__main__":
    unittest.main()
