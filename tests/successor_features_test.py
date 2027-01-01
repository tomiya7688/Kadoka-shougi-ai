"""Successor Features / GPI の核の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "successor_features"))

import successor_features as sf  # noqa: E402


# {
#   "責務": {"SuccessorFeaturesTest": "後継特徴の TD 学習、重みによる Policy の切り替え、GPI、転移の記録を確かめる"},
#   "処理": ["手計算の期待値と比べる", "不正入力が拒否されることを確かめる", "negative transfer が記録されることを確かめる"],
#   "補足": ["期待値はすべて手計算で書く"]
# }
class SuccessorFeaturesTest(unittest.TestCase):
    # {
    #   "責務": {"_spec": "抽象特徴 2 つとゲーム固有特徴 1 つの FeatureSpec を作る"},
    #   "処理": ["名前 tempo、risk、mobility（抽象）と material（ゲーム固有）を定義する"],
    #   "戻り値": "FeatureSpec",
    #   "補足": ["添字は tempo=0、risk=1、mobility=2、material=3"]
    # }
    def _spec(self) -> sf.FeatureSpec:
        return sf.FeatureSpec(
            ("tempo", "risk", "mobility", "material"), ("abstract", "abstract", "abstract", "game_specific")
        )

    # {
    #   "責務": {"test_td_update_single_terminal": "終局の 1 遷移で ψ が学習率 α の分だけ φ へ近づくことを確かめる"},
    #   "処理": ["alpha=0.5、φ=[1,2] で更新する", "ψ が [0.5, 1.0] になり、TD 誤差が 2 になることを確かめる"],
    #   "補足": ["終局なので次の ψ は零"]
    # }
    def test_td_update_single_terminal(self) -> None:
        table = sf.SuccessorTable(dim=2, gamma=0.9, alpha=0.5)
        error = table.td_update("s0", "a", [1.0, 2.0], "end", None, True)
        self.assertEqual(table.get("s0", "a"), [0.5, 1.0])
        self.assertAlmostEqual(error, 2.0)
        self.assertEqual(len(table), 1)

    # {
    #   "責務": {"test_td_update_bootstrap": "次の ψ を使ってブートストラップすることを確かめる"},
    #   "処理": ["gamma=0.5、alpha=1 で s1 の ψ を [2, 0] にする", "s0 から φ=[1,0] で更新し、ψ=[1,0]+0.5*[2,0]=[2,0] を確かめる"],
    #   "補足": ["alpha=1 なので更新値は目標そのもの"]
    # }
    def test_td_update_bootstrap(self) -> None:
        table = sf.SuccessorTable(dim=2, gamma=0.5, alpha=1.0)
        table.td_update("s1", "b", [2.0, 0.0], "end", None, True)
        table.td_update("s0", "a", [1.0, 0.0], "s1", "b", False)
        self.assertEqual(table.get("s0", "a"), [2.0, 0.0])

    # {
    #   "責務": {"test_w_does_not_change_psi": "報酬の好み w を変えても ψ が変わらないこと（feature occupancy と reward preference の分離）を確かめる"},
    #   "処理": ["ψ を学習し、その値を保存する", "w を 2 通りに変えて Q が変わることを確かめる", "ψ は変わらないことを確かめる"],
    #   "補足": ["Q は ψ と w の内積"]
    # }
    def test_w_does_not_change_psi(self) -> None:
        table = sf.SuccessorTable(dim=2, gamma=0.0, alpha=1.0)
        table.td_update("s", "a", [3.0, 1.0], "t", None, True)
        before = table.get("s", "a")
        self.assertEqual(sf.q_value(table, "s", "a", [1.0, 0.0]), 3.0)
        self.assertEqual(sf.q_value(table, "s", "a", [0.0, 2.0]), 2.0)
        self.assertEqual(table.get("s", "a"), before)

    # {
    #   "責務": {"test_weight_change_changes_policy": "同じ ψ でも重みを変えると greedy の手が変わることを確かめる"},
    #   "処理": ["a1 の ψ=[1,0]、a2 の ψ=[0,1] を学習する", "重み [1,0] と [0,1] で手が a1 と a2 になることを確かめる",
    #           "全局面で違う手になるので disagreement_rate が 1.0 になることを確かめる"],
    #   "補足": ["style の切り替えに当たる"]
    # }
    def test_weight_change_changes_policy(self) -> None:
        table = sf.SuccessorTable(dim=2, gamma=0.0, alpha=1.0)
        table.td_update("s", "a1", [1.0, 0.0], "t", None, True)
        table.td_update("s", "a2", [0.0, 1.0], "t", None, True)
        legal = ["a1", "a2"]
        self.assertEqual(sf.greedy_action(table, [1.0, 0.0], "s", legal), "a1")
        self.assertEqual(sf.greedy_action(table, [0.0, 1.0], "s", legal), "a2")
        result = sf.policy_disagreement(table, [1.0, 0.0], [0.0, 1.0], [("s", legal)])
        self.assertEqual(result, {"n": 1, "disagreement_rate": 1.0})

    # {
    #   "責務": {"test_gpi_takes_max_over_policies_and_preferences": "GPI が全 (policy, 好み) の組の最大で手を選ぶことを確かめる"},
    #   "処理": ["policy 0 は a1 を高く、policy 1 は a2 を高く評価する", "好み 2 つで組の最大を求める",
    #           "選ばれた手、値、policy と好みの添字を確かめる"],
    #   "補足": ["同点は先に現れた手（a1）を残す"]
    # }
    def test_gpi_takes_max_over_policies_and_preferences(self) -> None:
        t0 = sf.SuccessorTable(dim=2, gamma=0.0, alpha=1.0)
        t1 = sf.SuccessorTable(dim=2, gamma=0.0, alpha=1.0)
        t0.td_update("s", "a1", [2.0, 0.0], "t", None, True)
        t0.td_update("s", "a2", [1.0, 0.0], "t", None, True)
        t1.td_update("s", "a1", [0.0, 1.0], "t", None, True)
        t1.td_update("s", "a2", [0.0, 3.0], "t", None, True)
        choice = sf.gpi_action([t0, t1], [[1.0, 0.0], [0.0, 1.0]], "s", ["a1", "a2"])
        self.assertEqual(choice, sf.GpiChoice("a2", 3.0, 1, 1))

    # {
    #   "責務": {"test_gpi_rejects_empty_input": "GPI の不正入力（合法手なし・表なし）が拒否されることを確かめる"},
    #   "処理": ["合法手が空の場合と表が空の場合に ValueError になることを確かめる"],
    #   "補足": ["合法手がない局面は選べないので失敗する"]
    # }
    def test_gpi_rejects_empty_input(self) -> None:
        table = sf.SuccessorTable(dim=1)
        with self.assertRaises(ValueError):
            sf.gpi_action([table], [[1.0]], "s", [])
        with self.assertRaises(ValueError):
            sf.gpi_action([], [[1.0]], "s", ["a"])

    # {
    #   "責務": {"test_learn_from_transitions_counts_updates": "遷移の列の学習で件数と最大誤差が正しく集計されることを確かめる"},
    #   "処理": ["2 件の遷移（終局と非終局）を渡す", "件数が 2 で、最大誤差が手計算の値になることを確かめる",
    #           "必須キーがない遷移は ValueError になることを確かめる"],
    #   "補足": ["alpha=1、gamma=0.5 で誤差を手計算する（1 件目は 1.0、2 件目は 1 + 0.5 = 1.5）"]
    # }
    def test_learn_from_transitions_counts_updates(self) -> None:
        table = sf.SuccessorTable(dim=1, gamma=0.5, alpha=1.0)
        steps = [
            {"state": "s1", "action": "a", "phi": [1.0], "next_state": "end", "next_action": None, "done": True},
            {"state": "s0", "action": "a", "phi": [1.0], "next_state": "s1", "next_action": "a", "done": False},
        ]
        result = sf.learn_from_transitions(table, steps)
        self.assertEqual(result["updates"], 2)
        self.assertAlmostEqual(result["max_td_error"], 1.5)
        self.assertEqual(table.get("s0", "a"), [1.5])
        with self.assertRaises(ValueError):
            sf.learn_from_transitions(table, [{"state": "s"}])

    # {
    #   "責務": {"test_adjust_preference_from_results": "勝敗の特徴平均の差で好み w が動くことを確かめる"},
    #   "処理": ["勝ちの φ=[1,0]、負けの φ=[0,1] で lr=0.5 の調整を行う", "w が [0.5, -0.5] になることを確かめる",
    #           "片方が空なら ValueError になることを確かめる"],
    #   "補足": ["勝ちで多く出た特徴の重みが上がる"]
    # }
    def test_adjust_preference_from_results(self) -> None:
        w = sf.adjust_preference([0.0, 0.0], [[1.0, 0.0]], [[0.0, 1.0]], learning_rate=0.5)
        self.assertEqual(w, [0.5, -0.5])
        with self.assertRaises(ValueError):
            sf.adjust_preference([0.0, 0.0], [], [[0.0, 1.0]])

    # {
    #   "責務": {"test_preset_weights_follow_spec_order": "プリセットが spec の順に並び、無い特徴は 0 になることを確かめる"},
    #   "処理": ["style_attack を spec に当てて [tempo=1, risk=0.5, mobility=1, material=0] になることを確かめる",
    #           "spec に無い特徴を含むプリセットは ValueError になることを確かめる"],
    #   "補足": ["抽象特徴だけのプリセットはゲームを変えても使える"]
    # }
    def test_preset_weights_follow_spec_order(self) -> None:
        spec = self._spec()
        self.assertEqual(sf.preset_weights("style_attack", spec), [1.0, 0.5, 1.0, 0.0])
        small = sf.FeatureSpec(("material",), ("game_specific",))
        with self.assertRaises(ValueError):
            sf.preset_weights("style_attack", small)
        with self.assertRaises(ValueError):
            sf.preset_weights("unknown", spec)

    # {
    #   "責務": {"test_abstract_table_ignores_game_specific_features": "抽象特徴だけの表がゲーム固有特徴の変化に影響されないことを確かめる（分離）"},
    #   "処理": ["同じ抽象特徴で、ゲーム固有特徴だけが違う 2 つの φ を与える", "抽象射影は同じ値になることを確かめる", "抽象だけの表の ψ が同じになることを確かめる"],
    #   "補足": ["転移に使うのは抽象射影だけ"]
    # }
    def test_abstract_table_ignores_game_specific_features(self) -> None:
        spec = self._spec()
        phi_a = [1.0, 2.0, 3.0, 5.0]
        phi_b = [1.0, 2.0, 3.0, -7.0]
        self.assertEqual(sf.abstract_projection(spec, phi_a), [1.0, 2.0, 3.0])
        self.assertEqual(sf.abstract_projection(spec, phi_a), sf.abstract_projection(spec, phi_b))
        table_a = sf.SuccessorTable(dim=3, gamma=0.0, alpha=1.0)
        table_b = sf.SuccessorTable(dim=3, gamma=0.0, alpha=1.0)
        table_a.td_update("s", "a", sf.abstract_projection(spec, phi_a), "t", None, True)
        table_b.td_update("s", "a", sf.abstract_projection(spec, phi_b), "t", None, True)
        self.assertEqual(table_a.get("s", "a"), table_b.get("s", "a"))

    # {
    #   "責務": {"test_transfer_report_records_negative_transfer": "転移が基準より悪いとき negative_transfer が記録されることを確かめる"},
    #   "処理": ["転移は最悪の手、基準は最善の手を選ぶ 1 局面を作る", "利得が負になり negative_transfer が真になることを確かめる",
    #           "転移が最善の手を選ぶ場合は negative_transfer が偽になることを確かめる"],
    #   "補足": ["negative transfer を隠さずに記録する"]
    # }
    def test_transfer_report_records_negative_transfer(self) -> None:
        samples = [
            sf.TransferSample("s", ("good", "bad"), {"good": 1.0, "bad": 0.0}),
        ]
        worse = sf.transfer_report(lambda s, legal: "bad", lambda s, legal: "good", samples)
        self.assertTrue(worse["negative_transfer"])
        self.assertAlmostEqual(worse["transfer_gain"], -1.0)
        better = sf.transfer_report(lambda s, legal: "good", lambda s, legal: "bad", samples)
        self.assertFalse(better["negative_transfer"])
        self.assertEqual(better["transfer"]["agreement_rate"], 1.0)

    # {
    #   "責務": {"test_rejects_invalid_vectors": "bool や有限でない値、形の不正が拒否されることを確かめる"},
    #   "処理": ["True を含む φ、NaN を含む φ、長さの違う φ を渡して ValueError になることを確かめる"],
    #   "補足": ["bool は数として扱わない"]
    # }
    def test_rejects_invalid_vectors(self) -> None:
        table = sf.SuccessorTable(dim=2)
        with self.assertRaises(ValueError):
            table.td_update("s", "a", [True, 0.0], "t", None, True)
        with self.assertRaises(ValueError):
            table.td_update("s", "a", [float("nan"), 0.0], "t", None, True)
        with self.assertRaises(ValueError):
            table.td_update("s", "a", [1.0], "t", None, True)
        with self.assertRaises(ValueError):
            table.td_update("s", "a", [1.0, 0.0], "t", None, False)


if __name__ == "__main__":
    unittest.main()
