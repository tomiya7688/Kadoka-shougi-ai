"""山の上のプロペラスライム（Issue #399）の共有契約と Raw / Integrated / Full の単体試験。

確かめること: 入力チャネル数と行動次元の値、行動の索引の単射と範囲、不正な入力の拒否、
Raw / Integrated / Full の構成要素、合成の式、着手選択の同点規則・空候補・探索の値の欠落。
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core.propeller_modes import (  # noqa: E402
    ACTION_DIM,
    BOARD_ACTION_COUNT,
    BOARD_SQUARES,
    FEATURE_CHANNELS,
    FULL_SEARCH_WEIGHT,
    encode_board_action,
    encode_drop_action,
    feature_shape,
    integrated_score,
    mode_components,
    select_action,
)


# {
#   "責務": {"PropellerModesTest": "共有契約と Raw / Integrated / Full の純粋関数を検査する"},
#   "処理": ["既定値の数を確かめる", "境界と不正な入力を確かめる", "モードごとの着手選択を確かめる"],
#   "引数": {},
#   "戻り値": {"result": "unittest の結果"}
# }
class PropellerModesTest(unittest.TestCase):
    # {"責務": {"test_feature_shape": "入力チャネル数が 28 + 14 = 42、盤面が 9x9 であることを確かめる"}, "処理": ["feature_shape と定数を比べる"], "引数": {}, "戻り値": []}
    def test_feature_shape(self) -> None:
        self.assertEqual(FEATURE_CHANNELS, 42)
        self.assertEqual(feature_shape(), (42, 9, 9))
        self.assertEqual(BOARD_SQUARES, 81)

    # {"責務": {"test_action_dim": "行動次元が 盤上の手 13122 + 打つ手 567 = 13689 であることを確かめる"}, "処理": ["定数を手で求めた値と比べる"], "引数": {}, "戻り値": []}
    def test_action_dim(self) -> None:
        self.assertEqual(BOARD_ACTION_COUNT, 81 * 81 * 2)
        self.assertEqual(ACTION_DIM, 81 * 81 * 2 + 7 * 81)

    # {"責務": {"test_encode_is_injective_and_bounded": "盤上の手と打つ手の索引が重複せず、行動次元の範囲に収まることを確かめる"}, "処理": ["出発と到達の全組と成りの 2 通りを写す", "打つ手の全組を写す", "集合の大きさと最大値を比べる"], "引数": {}, "戻り値": []}
    def test_encode_is_injective_and_bounded(self) -> None:
        seen = set()
        for f in range(BOARD_SQUARES):
            for t in range(BOARD_SQUARES):
                if f == t:
                    continue
                for p in (False, True):
                    seen.add(encode_board_action(f, t, p))
        for h in range(7):
            for t in range(BOARD_SQUARES):
                seen.add(encode_drop_action(h, t))
        self.assertEqual(len(seen), 81 * 80 * 2 + 7 * 81)
        self.assertTrue(all(0 <= i < ACTION_DIM for i in seen))
        self.assertEqual(encode_board_action(0, 1, False), 2)
        self.assertEqual(encode_drop_action(0, 0), BOARD_ACTION_COUNT)

    # {"責務": {"test_encode_rejects_invalid": "範囲外・出発と到達が同じ・持ち駒の種類の誤りを ValueError で拒否することを確かめる"}, "処理": ["不正な引数で呼ぶ"], "引数": {}, "戻り値": []}
    def test_encode_rejects_invalid(self) -> None:
        with self.assertRaises(ValueError):
            encode_board_action(81, 0, False)
        with self.assertRaises(ValueError):
            encode_board_action(5, 5, True)
        with self.assertRaises(ValueError):
            encode_drop_action(7, 0)
        with self.assertRaises(ValueError):
            encode_drop_action(0, -1)

    # {"責務": {"test_mode_components": "Raw / Integrated / Full の構成要素が既定どおりで、未知の名前を拒否することを確かめる"}, "処理": ["三つのモードの組を比べる", "未知の名前で例外を確かめる"], "引数": {}, "戻り値": []}
    def test_mode_components(self) -> None:
        self.assertEqual(mode_components("raw"), ("network",))
        self.assertEqual(mode_components("Integrated"), ("network", "evaluator"))
        self.assertEqual(mode_components("full"), ("network", "evaluator", "search"))
        with self.assertRaises(ValueError):
            mode_components("unknown")

    # {"責務": {"test_integrated_score": "合成の式と重みの境界、有限でない値の拒否を確かめる"}, "処理": ["重み 0.5 の値を手で求めて比べる", "重み 0 と 1 で端を確かめる", "範囲外と NaN を拒否する"], "引数": {}, "戻り値": []}
    def test_integrated_score(self) -> None:
        self.assertAlmostEqual(integrated_score(0.8, 0.2), 0.5)
        self.assertAlmostEqual(integrated_score(0.8, 0.2, weight=1.0), 0.8)
        self.assertAlmostEqual(integrated_score(0.8, 0.2, weight=0.0), 0.2)
        with self.assertRaises(ValueError):
            integrated_score(0.0, 0.0, weight=1.5)
        with self.assertRaises(ValueError):
            integrated_score(float("nan"), 0.0)

    # {"責務": {"test_select_raw_ignores_evaluator": "Raw は推論の値だけで選ぶことを確かめる"}, "処理": ["評価器だけ高い手と推論だけ高い手を並べる"], "引数": {}, "戻り値": []}
    def test_select_raw_ignores_evaluator(self) -> None:
        cands = [(10, 0.1, 0.9), (11, 0.7, -0.5)]
        self.assertEqual(select_action("raw", cands), 11)

    # {"責務": {"test_select_integrated_blends": "Integrated は合成値で選ぶことを確かめる"}, "処理": ["推論と評価器の合成値が高い手を選ぶ"], "引数": {}, "戻り値": []}
    def test_select_integrated_blends(self) -> None:
        cands = [(10, 0.1, 0.9), (11, 0.7, -0.5)]
        # 合成値: 10 は 0.5、11 は 0.1
        self.assertEqual(select_action("integrated", cands), 10)

    # {"責務": {"test_select_full_requires_search": "Full は探索の値が無いと拒否し、ある時は探索の重みで選ぶことを確かめる"}, "処理": ["探索の値なしで例外を確かめる", "探索の値を与えて選択が変わることを確かめる"], "引数": {}, "戻り値": []}
    def test_select_full_requires_search(self) -> None:
        cands = [(10, 0.5, 0.5), (11, 0.5, 0.5)]
        with self.assertRaises(ValueError):
            select_action("full", cands)
        with self.assertRaises(ValueError):
            select_action("full", cands, search_scores={10: 0.0})
        self.assertEqual(select_action("full", cands, search_scores={10: 0.0, 11: 1.0}), 11)
        self.assertEqual(FULL_SEARCH_WEIGHT, 0.5)

    # {"責務": {"test_select_tie_and_empty": "同点は索引の小さい手、空候補と索引の重複は拒否することを確かめる"}, "処理": ["同点の候補を並べて索引が小さい方を確かめる", "空候補と重複で例外を確かめる"], "引数": {}, "戻り値": []}
    def test_select_tie_and_empty(self) -> None:
        self.assertEqual(select_action("raw", [(12, 0.3, 0.0), (7, 0.3, 0.0)]), 7)
        with self.assertRaises(ValueError):
            select_action("raw", [])
        with self.assertRaises(ValueError):
            select_action("raw", [(3, 0.1, 0.0), (3, 0.2, 0.0)])


if __name__ == "__main__":
    unittest.main()
