"""スタイル発見の純粋部分 v1 の検査（標準ライブラリの unittest のみを使う、Issue #275）。"""

from __future__ import annotations

import math
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "unsupervised_style"))

import unsupervised_style as us  # noqa: E402

VOCAB = ["attack", "defend", "trade"]


# {
#   "責務": {"UnsupervisedStyleTest": "スタイル発見の純粋部分（頻度の分布・距離・割り当て）の計算と検証を確かめる"},
#   "処理": ["頻度の分布を手計算の値と比べる", "距離の既知の値と性質（同一・対称・範囲）を確かめる", "最も近い代表への割り当てと同率の規則を確かめる", "不正な入力の拒否を確かめる"],
#   "補足": ["期待値は手計算の式で書く"]
# }
class UnsupervisedStyleTest(unittest.TestCase):
    # {
    #   "責務": {"test_frequency_profile_known": "行動の記録から手計算の頻度の分布が出ることを確かめる"},
    #   "処理": ["attack 2 件、defend 1 件、trade 1 件の記録を作る", "語彙の順に 0.5, 0.25, 0.25 になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_frequency_profile_known(self) -> None:
        profile = us.build_frequency_profile(
            ["attack", "attack", "defend", "trade"], VOCAB
        )
        self.assertEqual(profile, [0.5, 0.25, 0.25])

    # {
    #   "責務": {"test_frequency_profile_follows_vocabulary_order": "分布の並び順が語彙の順になることを確かめる"},
    #   "処理": ["語彙を逆順にして同じ記録を使う", "分布が逆順に並ぶことを確認する", "出現しない行動が 0.0 になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_frequency_profile_follows_vocabulary_order(self) -> None:
        profile = us.build_frequency_profile(["trade"], list(reversed(VOCAB)))
        self.assertEqual(profile, [1.0, 0.0, 0.0])

    # {
    #   "責務": {"test_frequency_profile_rejects_invalid_input": "空の記録・語彙外のラベル・不正な語彙を拒否することを確かめる"},
    #   "処理": ["空の記録、語彙外のラベル、非文字列のラベルを順に渡す", "空の語彙と重複のある語彙を渡す", "ValueError になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_frequency_profile_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            us.build_frequency_profile([], VOCAB)
        with self.assertRaises(ValueError):
            us.build_frequency_profile(["rush"], VOCAB)
        with self.assertRaises(ValueError):
            us.build_frequency_profile([1], VOCAB)
        with self.assertRaises(ValueError):
            us.build_frequency_profile(["attack"], [])
        with self.assertRaises(ValueError):
            us.build_frequency_profile(["attack"], ["attack", "attack"])
        with self.assertRaises(ValueError):
            us.build_frequency_profile(["attack"], ["attack", ""])

    # {
    #   "責務": {"test_distance_identical_is_zero": "同じ分布の距離が 0 になることを確かめる"},
    #   "処理": ["同じ分布を 2 回渡す", "距離が 0.0 になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_distance_identical_is_zero(self) -> None:
        p = [0.5, 0.25, 0.25]
        self.assertEqual(us.style_distance(p, p), 0.0)

    # {
    #   "責務": {"test_distance_disjoint_is_one": "台集合が重ならない分布の距離が最大の 1.0 になることを確かめる"},
    #   "処理": ["[1, 0, 0] と [0, 1, 0] を渡す", "距離が 1.0 になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_distance_disjoint_is_one(self) -> None:
        self.assertTrue(
            math.isclose(us.style_distance([1.0, 0.0, 0.0], [0.0, 1.0, 0.0]), 1.0)
        )

    # {
    #   "責務": {"test_distance_known_value_and_symmetry": "既知の値の手計算と対称性を確かめる"},
    #   "処理": ["p = [0.5, 0.5], q = [1, 0] の JS ダイバージェンス（底 2）を手計算の式で求める", "その平方根と距離が一致することを確認する", "引数を入れ替えても同じ値になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_distance_known_value_and_symmetry(self) -> None:
        # 混合分布 m = [0.75, 0.25] とする。KL(p||m) = 0.5*log2(2/3) + 0.5、KL(q||m) = log2(4/3)
        divergence = 0.5 * (0.5 * math.log2(2 / 3) + 0.5 + math.log2(4 / 3))
        expected = math.sqrt(divergence)
        d_pq = us.style_distance([0.5, 0.5], [1.0, 0.0])
        self.assertTrue(math.isclose(d_pq, expected, rel_tol=1e-12))
        self.assertEqual(d_pq, us.style_distance([1.0, 0.0], [0.5, 0.5]))

    # {
    #   "責務": {"test_distance_rejects_invalid_input": "要素数の不一致・負の値・合計が 1 でない分布を拒否することを確かめる"},
    #   "処理": ["要素数が違う組を渡す", "負の値を含む分布を渡す", "合計が 1 でない分布を渡す", "ValueError になることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_distance_rejects_invalid_input(self) -> None:
        with self.assertRaises(ValueError):
            us.style_distance([0.5, 0.5], [1.0, 0.0, 0.0])
        with self.assertRaises(ValueError):
            us.style_distance([1.5, -0.5], [0.5, 0.5])
        with self.assertRaises(ValueError):
            us.style_distance([0.5, 0.4], [0.5, 0.5])
        with self.assertRaises(ValueError):
            us.style_distance([True, 0.0], [0.5, 0.5])

    # {
    #   "責務": {"test_assign_to_nearest_representative": "各特徴が最も近い代表の番号に割り当てられることを確かめる"},
    #   "処理": ["代表 0 を attack 寄り、代表 1 を defend 寄りにする", "2 つの特徴をそれぞれの寄りに近づける", "番号 0 と 1 が返ることを確認する", "距離が代表との距離と一致することを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_assign_to_nearest_representative(self) -> None:
        reps = [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]]
        profiles = [[0.9, 0.1, 0.0], [0.2, 0.8, 0.0]]
        result = us.assign_styles(profiles, reps)
        self.assertEqual([item["style"] for item in result], [0, 1])
        self.assertTrue(
            math.isclose(result[0]["distance"], us.style_distance(profiles[0], reps[0]))
        )

    # {
    #   "責務": {"test_assign_tie_takes_smaller_index": "距離が同じ代表が複数あるとき番号の小さい方を選ぶことを確かめる"},
    #   "処理": ["同じ分布の代表 2 件を並べる", "同じ距離になる特徴を渡す", "番号 0 が返ることを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_assign_tie_takes_smaller_index(self) -> None:
        reps = [[1.0, 0.0, 0.0], [1.0, 0.0, 0.0]]
        result = us.assign_styles([[0.5, 0.5, 0.0]], reps)
        self.assertEqual(result[0]["style"], 0)

    # {
    #   "責務": {"test_assign_edge_cases": "特徴が空のとき空を返し、代表が空・不正のとき拒否することを確かめる"},
    #   "処理": ["特徴が空の list を渡して空の結果を確認する", "代表が空の list を渡して ValueError を確認する", "代表の要素数が揃わない場合に ValueError を確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_assign_edge_cases(self) -> None:
        self.assertEqual(us.assign_styles([], [[1.0, 0.0]]), [])
        with self.assertRaises(ValueError):
            us.assign_styles([[1.0, 0.0]], [])
        with self.assertRaises(ValueError):
            us.assign_styles([[1.0, 0.0]], [[1.0, 0.0], [1.0, 0.0, 0.0]])

    # {
    #   "責務": {"test_deterministic": "同じ入力を 2 回渡して同じ結果になることを確かめる"},
    #   "処理": ["同じ記録で分布を 2 回作る", "同じ代表へ 2 回割り当てる", "結果が一致することを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_deterministic(self) -> None:
        actions = ["attack", "trade", "defend", "attack"]
        first = us.build_frequency_profile(actions, VOCAB)
        second = us.build_frequency_profile(actions, VOCAB)
        self.assertEqual(first, second)
        reps = [[1.0, 0.0, 0.0], [0.0, 0.0, 1.0]]
        self.assertEqual(
            us.assign_styles([first], reps), us.assign_styles([second], reps)
        )

    # {
    #   "責務": {"test_trajectory_diversity_known": "多様性が組の距離の平均として出ることを確かめる"},
    #   "処理": ["同一の特徴 2 件を渡して 0.0 を確認する", "台が重ならない 2 件を渡して 1.0 を確認する", "3 件の平均が組の距離の平均と一致することを確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_trajectory_diversity_known(self) -> None:
        same = [[1.0, 0.0, 0.0], [1.0, 0.0, 0.0]]
        self.assertEqual(us.trajectory_diversity(same), 0.0)
        disjoint = [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0]]
        self.assertAlmostEqual(us.trajectory_diversity(disjoint), 1.0, places=12)
        three = [[1.0, 0.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]]
        pairs = [
            us.style_distance(three[i], three[j])
            for i in range(3)
            for j in range(i + 1, 3)
        ]
        self.assertAlmostEqual(
            us.trajectory_diversity(three), sum(pairs) / 3, places=12
        )

    # {
    #   "責務": {"test_trajectory_diversity_small_inputs": "2 件未満は 0.0、不正な入力は拒否されることを確かめる"},
    #   "処理": ["空の list と 1 件で 0.0 を確認する", "要素数の違う特徴と list でない入力で ValueError を確認する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_trajectory_diversity_small_inputs(self) -> None:
        self.assertEqual(us.trajectory_diversity([]), 0.0)
        self.assertEqual(us.trajectory_diversity([[1.0, 0.0, 0.0]]), 0.0)
        with self.assertRaises(ValueError):
            us.trajectory_diversity([[1.0, 0.0, 0.0], [1.0, 0.0]])
        with self.assertRaises(ValueError):
            us.trajectory_diversity("abc")
        with self.assertRaises(ValueError):
            us.trajectory_diversity([1.0, 0.0])

    # {
    #   "責務": {"test_judge_style_keep_thresholds": "保存の判定が閾値の境界で正しく分かれることを確かめる"},
    #   "処理": ["3 指標とも閾値ちょうどの時は保存する", "強さだけ閾値未満の時は strength だけを理由にする", "全て閾値未満の時は判定の順に 3 件の理由を返す"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_judge_style_keep_thresholds(self) -> None:
        s, u, d = (
            us.STYLE_STRENGTH_MIN,
            us.STYLE_UNIQUE_MATCHUP_MIN,
            us.STYLE_DATA_DIVERSITY_MIN,
        )
        self.assertEqual(us.judge_style_keep(s, u, d), {"keep": True, "reasons": []})
        self.assertEqual(
            us.judge_style_keep(s - 0.01, u, d),
            {"keep": False, "reasons": ["strength"]},
        )
        self.assertEqual(
            us.judge_style_keep(1.0, 0.0, 0.0),
            {"keep": False, "reasons": ["unique_matchup", "data_diversity"]},
        )
        self.assertEqual(
            us.judge_style_keep(0.0, 0.0, 0.0),
            {
                "keep": False,
                "reasons": ["strength", "unique_matchup", "data_diversity"],
            },
        )

    # {
    #   "責務": {"test_judge_style_keep_rejects_invalid_input": "判定の入力が数でない・範囲外・有限でない時に拒否することを確かめる"},
    #   "処理": ["bool、文字列、None を拒否する", "負の値、1 より大きい値、NaN、無限大を拒否する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_judge_style_keep_rejects_invalid_input(self) -> None:
        for bad in [True, "0.5", None, -0.1, 1.1, math.nan, math.inf]:
            with self.assertRaises(ValueError):
                us.judge_style_keep(bad, 0.5, 0.5)
            with self.assertRaises(ValueError):
                us.judge_style_keep(0.5, bad, 0.5)
            with self.assertRaises(ValueError):
                us.judge_style_keep(0.5, 0.5, bad)


if __name__ == "__main__":
    unittest.main()
