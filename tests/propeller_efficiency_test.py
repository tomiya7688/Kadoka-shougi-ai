"""山の上のプロペラスライム（Issue #399）の効率 Pareto フロンティアの単体試験。

確かめること: 上回られない点だけが残ること、入力の順序が保たれること、同点が両方残ること、
不正なコスト・強さが ValueError になること。
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core.efficiency import EfficiencyPoint, pareto_frontier  # noqa: E402


# {
#   "責務": {"ParetoFrontierTest": "効率 Pareto フロンティアの検査を行う"},
#   "処理": ["小さな点の集合で残る点を確かめる", "不正な入力が ValueError になることを確かめる"],
#   "引数": {},
#   "戻り値": {"result": "unittest の結果"}
# }
class ParetoFrontierTest(unittest.TestCase):
    # {"責務": {"test_dominated_points_are_removed": "上回られる点が除かれ、残る点の順序が保たれることを確かめる"}, "処理": ["強さとコストの組を入れる", "残る名前を見る"], "引数": {}, "戻り値": []}
    def test_dominated_points_are_removed(self) -> None:
        points = [
            EfficiencyPoint("a", strength=100.0, cost=10.0),
            EfficiencyPoint("b", strength=90.0, cost=12.0),  # a に上回られる
            EfficiencyPoint("c", strength=120.0, cost=20.0),
            EfficiencyPoint("d", strength=110.0, cost=25.0),  # c に上回られる
        ]
        names = [p.name for p in pareto_frontier(points)]
        self.assertEqual(names, ["a", "c"])

    # {"責務": {"test_equal_points_both_remain": "同じ強さとコストの点は互いに上回らないので両方残ることを確かめる"}, "処理": ["同点の 2 件を入れる"], "引数": {}, "戻り値": []}
    def test_equal_points_both_remain(self) -> None:
        points = [
            EfficiencyPoint("x", strength=50.0, cost=5.0),
            EfficiencyPoint("y", strength=50.0, cost=5.0),
        ]
        self.assertEqual([p.name for p in pareto_frontier(points)], ["x", "y"])

    # {"責務": {"test_empty_input": "空の入力に空の結果を返すことを確かめる"}, "処理": ["空の列を入れる"], "引数": {}, "戻り値": []}
    def test_empty_input(self) -> None:
        self.assertEqual(pareto_frontier([]), [])

    # {"責務": {"test_invalid_values_are_rejected": "コストが 0 以下・非有限、強さが非有限の時に ValueError になることを確かめる"}, "処理": ["不正な点を 1 件ずつ入れる"], "引数": {}, "戻り値": []}
    def test_invalid_values_are_rejected(self) -> None:
        bad = [
            EfficiencyPoint("zero", strength=1.0, cost=0.0),
            EfficiencyPoint("neg", strength=1.0, cost=-1.0),
            EfficiencyPoint("inf", strength=1.0, cost=float("inf")),
            EfficiencyPoint("nan_strength", strength=float("nan"), cost=1.0),
        ]
        for p in bad:
            with self.subTest(point=p.name):
                with self.assertRaises(ValueError):
                    pareto_frontier([p])


if __name__ == "__main__":
    unittest.main()
