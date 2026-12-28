#!/usr/bin/env python3
# {
#   "責務": "近似候補の既定閾値が合成データの推定値と一致することを確かめる",
#   "依存": ["tools/move_selector/estimate_near_best_threshold.py", "move_selector.hpp"]
# }
"""NearBestRandomizer の既定閾値の検査（Issue #55）。"""

import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "move_selector"))

import estimate_near_best_threshold as estimator  # noqa: E402


# {
#   "責務": "閾値の推定と C++ の既定値の整合を検査する"
# }
class NearBestThresholdTest(unittest.TestCase):
    # {
    #   "責務": "C++ の既定値が推定値と同じであることを確かめる",
    #   "処理": ["ヘッダから定数を読む", "推定値と比べる"],
    #   "戻り値": "なし"
    # }
    def test_header_default_matches_estimate(self):
        header = (ROOT / "tools/move_selector/include/kadoka/move_selector/move_selector.hpp").read_text(
            encoding="utf-8")
        match = re.search(r"kNearBestDefaultThreshold = ([0-9.]+);", header)
        self.assertIsNotNone(match)
        self.assertEqual(float(match.group(1)), estimator.estimate_threshold())

    # {
    #   "責務": "既定値が全条件で両方の重みの損失予算を守ることを確かめる",
    #   "処理": ["条件と重みごとに損失を求める", "argmax の損失の予算倍率以下かを比べる"],
    #   "戻り値": "なし"
    # }
    def test_default_keeps_loss_budget(self):
        index = estimator.GRID.index(estimator.estimate_threshold())
        self.assertGreater(index, 0)
        for scenario in estimator.SCENARIOS:
            for linear_gap in (False, True):
                losses = estimator.expected_losses(*scenario, linear_gap=linear_gap)
                self.assertLessEqual(losses[index], losses[0] * estimator.LOSS_BUDGET_RATIO)


if __name__ == "__main__":
    unittest.main()
