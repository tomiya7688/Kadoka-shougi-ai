"""おばけ かどかの完了条件 22 再判定の純粋部分の単体テスト（Issue #519）。"""

import json
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "obake_kadoka"))
import completion22  # noqa: E402

# Issue #519 本文と記録の調整結果（seed_base=400000、200 局、決着の勝ち/負け）
TUNING = [
    {"mobility_weight": 0, "wins": 103, "losses": 34},
    {"mobility_weight": 1, "wins": 47, "losses": 45},
    {"mobility_weight": 2, "wins": 50, "losses": 65},
    {"mobility_weight": 3, "wins": 37, "losses": 65},
    {"mobility_weight": 4, "wins": 25, "losses": 72},
]


# {
#   "責務": {"TestCompletion22": "再判定の純粋部分の期待値を検査する"},
#   "処理": ["決着の勝率と範囲判定を検査する", "候補選択と判定を検査する", "seed の重なりを検査する"],
#   "引数": {},
#   "戻り値": {}
# }
class TestCompletion22(unittest.TestCase):
    # {
    #   "責務": {"test_decisive_rate": "決着の勝率を求める"},
    #   "処理": ["決着が無ければ None", "引き分けを含めず割る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_decisive_rate(self):
        self.assertIsNone(completion22.decisive_rate(0, 0))
        self.assertAlmostEqual(completion22.decisive_rate(47, 45), 47 / 92)

    # {
    #   "責務": {"test_band_boundaries": "範囲の下限を含まず上限を含むことを検査する"},
    #   "処理": ["0.5 は範囲外", "0.65 は範囲内", "0.651 は範囲外", "None は範囲外"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_band_boundaries(self):
        self.assertFalse(completion22.in_moderate_band(0.5))
        self.assertTrue(completion22.in_moderate_band(0.65))
        self.assertFalse(completion22.in_moderate_band(0.651))
        self.assertFalse(completion22.in_moderate_band(None))
        self.assertTrue(completion22.in_moderate_band(13 / 20))

    # {
    #   "責務": {"test_select_recorded_tuning": "記録の調整結果から mobility_weight=1 が選ばれることを検査する"},
    #   "処理": ["範囲内は 1 だけ（0.511）", "選んだ候補の勝率を確認する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_select_recorded_tuning(self):
        chosen = completion22.select_candidate(TUNING)
        self.assertEqual(chosen["mobility_weight"], 1)
        self.assertAlmostEqual(chosen["rate"], 47 / 92)

    # {
    #   "責務": {"test_select_none_when_no_candidate": "範囲内の候補が無い時は None を返すことを検査する"},
    #   "処理": ["全候補が範囲外なら None", "空の一覧も None"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_select_none_when_no_candidate(self):
        outside = [
            {"mobility_weight": 0, "wins": 9, "losses": 1},
            {"mobility_weight": 4, "wins": 1, "losses": 9},
        ]
        self.assertIsNone(completion22.select_candidate(outside))
        self.assertIsNone(completion22.select_candidate([]))

    # {
    #   "責務": {"test_select_tie_breaks_by_smaller_weight": "同率なら mobility_weight が小さい方を選ぶことを検査する"},
    #   "処理": ["同じ勝率の 2 候補を逆順で渡す", "小さい重みが選ばれる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_select_tie_breaks_by_smaller_weight(self):
        tied = [
            {"mobility_weight": 3, "wins": 35, "losses": 25},
            {"mobility_weight": 2, "wins": 35, "losses": 25},
        ]
        self.assertEqual(completion22.select_candidate(tied)["mobility_weight"], 2)

    # {
    #   "責務": {"test_judge_recorded_held_out": "記録の判定（54 勝 51 敗）が不合格になることを検査する"},
    #   "処理": ["下限が 0.420 付近", "判定の基準 0.5 を超えない"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_judge_recorded_held_out(self):
        result = completion22.judge_held_out(54, 51)
        self.assertAlmostEqual(result["rate"], 54 / 105, places=6)
        self.assertAlmostEqual(result["lower"], 0.420, places=3)
        self.assertFalse(result["passed"])

    # {
    #   "責務": {"test_select_closest_to_center": "範囲の中央に近い候補が選ばれることを検査する"},
    #   "処理": ["0.52 と 0.60 の候補では 0.60（中央 0.575 に近い）を選ぶ", "選んだ候補の rate を確認する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_select_closest_to_center(self):
        pair = [
            {"mobility_weight": 0, "wins": 13, "losses": 12},
            {"mobility_weight": 1, "wins": 3, "losses": 2},
        ]
        chosen = completion22.select_candidate(pair)
        self.assertEqual(chosen["mobility_weight"], 1)
        self.assertAlmostEqual(chosen["rate"], 0.6)

    # {
    #   "責務": {"test_judge_pass_and_empty": "合格・圧倒による不合格・判定対局が無い場合を検査する"},
    #   "処理": ["60 勝 40 敗（勝率 0.6、下限 0.5 超）は合格", "80 勝 20 敗は下限が 0.5 超でも勝率が 0.65 を超えるため不合格", "0 勝 0 敗は不合格で勝率は None"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_judge_pass_and_empty(self):
        self.assertTrue(completion22.judge_held_out(60, 40)["passed"])
        self.assertFalse(completion22.judge_held_out(80, 20)["passed"])
        empty = completion22.judge_held_out(0, 0)
        self.assertFalse(empty["passed"])
        self.assertIsNone(empty["rate"])

    # {
    #   "責務": {"test_seed_conflicts": "seed の基点の重なりを検査する"},
    #   "処理": ["記録の基点は重ならない", "200 局未満の差は重なりとして返す"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_seed_conflicts(self):
        recorded = {
            "rule_0": 0,
            "tuning_400000": 400000,
            "held_out_500000": 500000,
            "sweep_tuning_900000": 900000,
            "sweep_held_out_1100000": 1100000,
        }
        self.assertEqual(completion22.find_seed_conflicts(recorded), [])
        overlapping = {"a": 500000, "b": 500150, "c": 600000}
        self.assertEqual(completion22.find_seed_conflicts(overlapping), [("a", "b")])


# {
#   "責務": {"TestWeightConfig": "機動性の重みの設定の読込・保存・更新を検査する"},
#   "処理": ["既定値の読込、保存と読込の往復、調整結果からの更新、使用済み seed の拒否を確かめる"],
#   "引数": {},
#   "戻り値": {}
# }
class TestWeightConfig(unittest.TestCase):
    # {
    #   "責務": {"test_load_missing_returns_default": "設定ファイルが無ければ既定値を返すことを検査する"},
    #   "処理": ["存在しないパスを読む", "既定の 4 と空の history を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_load_missing_returns_default(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = completion22.load_weight_config(os.path.join(tmp, "none.json"))
        self.assertEqual(config, {"mobility_weight": 4, "history": []})

    # {
    #   "責務": {"test_save_and_load_round_trip": "保存した設定を読み直せることを検査する"},
    #   "処理": ["保存先の親ディレクトリを作る", "書いた値を読み直して一致を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_save_and_load_round_trip(self):
        config = {"mobility_weight": 1, "history": [{"label": "t", "seed_base": 400000, "chosen": 1, "rate": 47 / 92}]}
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "sub", "weight.json")
            completion22.save_weight_config(path, config)
            with open(path, encoding="utf-8") as handle:
                self.assertEqual(json.load(handle), config)
            self.assertEqual(completion22.load_weight_config(path), config)

    # {
    #   "責務": {"test_update_from_tuning": "調整結果から重みを更新し履歴に残すことを検査する"},
    #   "処理": ["記録の調整から 1 を選ぶ", "元の設定は変わらないことを確かめる", "history に 1 件追加されることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_update_from_tuning(self):
        original = {"mobility_weight": 4, "history": []}
        updated = completion22.update_weight_from_tuning(original, TUNING, 400000, "調整1")
        self.assertEqual(updated["mobility_weight"], 1)
        self.assertEqual(len(updated["history"]), 1)
        self.assertEqual(updated["history"][0]["seed_base"], 400000)
        self.assertEqual(original, {"mobility_weight": 4, "history": []})

    # {
    #   "責務": {"test_update_falls_back_to_default": "範囲内の候補が無ければ既定値 4 を採ることを検査する"},
    #   "処理": ["全候補が範囲外の調整を渡す", "重みが 4、rate が None になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_update_falls_back_to_default(self):
        outside = [{"mobility_weight": 0, "wins": 9, "losses": 1}]
        updated = completion22.update_weight_from_tuning({"mobility_weight": 1, "history": []}, outside, 900000, "調整2")
        self.assertEqual(updated["mobility_weight"], 4)
        self.assertIsNone(updated["history"][0]["rate"])

    # {
    #   "責務": {"test_update_rejects_used_seed": "使用済みの seed_base を拒否することを検査する"},
    #   "処理": ["1 回目の更新で 400000 を使う", "同じ 400000 の 2 回目は ValueError になる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_update_rejects_used_seed(self):
        first = completion22.update_weight_from_tuning({"mobility_weight": 4, "history": []}, TUNING, 400000, "調整1")
        with self.assertRaises(ValueError):
            completion22.update_weight_from_tuning(first, TUNING, 400000, "調整1の再実行")


if __name__ == "__main__":
    unittest.main()
