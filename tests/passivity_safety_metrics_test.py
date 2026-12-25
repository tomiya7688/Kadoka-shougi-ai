"""Over-Defense / Passivity の安全性指標 v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "passivity_regression"))

import safety_metrics as sm  # noqa: E402


# {
#   "責務": {"PassivitySafetyMetricsTest": "safe-regret と千日手依存の値・境界・不正入力の拒否を確かめる"},
#   "処理": ["手計算の regret と率と比べる", "安全でない・依存しない場合を確かめる", "件数 0・不正な候補・閾値の省略を拒否する"],
#   "補足": ["期待値は候補手の表を手で読んで書く"]
# }
class PassivitySafetyMetricsTest(unittest.TestCase):
    # {
    #   "責務": {"_cand": "候補手の dict を作る"},
    #   "処理": ["move, risk, utility を並べる", "is_repetition を指定された時だけ加える"],
    #   "引数": {"move": "手の識別子", "risk": "危険度", "utility": "有利さ", "rep": "千日手かどうか（省略可）"},
    #   "戻り値": "候補手の dict",
    #   "補足": ["rep が None のときは is_repetition を持たせない（safe-regret 用）"]
    # }
    @staticmethod
    def _cand(move: str, risk: float, utility: float, rep: bool | None = None) -> dict:
        item: dict = {"move": move, "risk": risk, "utility": utility}
        if rep is not None:
            item["is_repetition"] = rep
        return item

    # {
    #   "責務": {"_decision": "選んだ手と候補手から局面の判断を作る"},
    #   "処理": ["chosen と candidates を dict にまとめる"],
    #   "引数": {"chosen": "選んだ手の識別子", "candidates": "候補手の list"},
    #   "戻り値": "局面の判断の dict",
    #   "補足": ["試験用の薄い関数"]
    # }
    @staticmethod
    def _decision(chosen: str, candidates: list[dict]) -> dict:
        return {"chosen": chosen, "candidates": candidates}

    # ---- safe-regret ----

    def test_safe_regret_values(self) -> None:
        # 局面 1: 安全候補は a(u1.0), b(u0.5)。c は危険（risk 0.9 > 0.5）なので対象外。b を選ぶ → regret 0.5
        d1 = self._decision("b", [self._cand("a", 0.1, 1.0), self._cand("b", 0.2, 0.5), self._cand("c", 0.9, 2.0)])
        # 局面 2: 安全候補の最良 a を選ぶ → regret 0.0
        d2 = self._decision("a", [self._cand("a", 0.1, 1.0), self._cand("b", 0.2, 0.5)])
        # 局面 3: 危険な c を選ぶ → 対象外（n_unsafe_choice に数える）
        d3 = self._decision("c", [self._cand("a", 0.1, 1.0), self._cand("c", 0.9, 2.0)])
        r = sm.judge_safe_regret([d1, d2, d3], risk_limit=0.5)
        self.assertEqual(r["n_decisions"], 3)
        self.assertEqual(r["n_scored"], 2)
        self.assertEqual(r["n_unsafe_choice"], 1)
        self.assertAlmostEqual(r["mean_regret"], 0.25)
        self.assertAlmostEqual(r["max_regret"], 0.5)

    def test_safe_regret_boundary_is_safe(self) -> None:
        # risk がちょうど閾値の手は安全とみなす（上限を含む）
        d = self._decision("b", [self._cand("a", 0.5, 1.0), self._cand("b", 0.5, 0.25)])
        r = sm.judge_safe_regret([d], risk_limit=0.5)
        self.assertEqual(r["n_scored"], 1)
        self.assertAlmostEqual(r["mean_regret"], 0.75)

    def test_safe_regret_all_unsafe_gives_none(self) -> None:
        # 採点が 0 件なら平均と最大は None（0.0 で埋めない）
        d = self._decision("c", [self._cand("a", 0.1, 1.0), self._cand("c", 0.9, 2.0)])
        r = sm.judge_safe_regret([d], risk_limit=0.5)
        self.assertEqual(r["n_scored"], 0)
        self.assertIsNone(r["mean_regret"])
        self.assertIsNone(r["max_regret"])

    def test_safe_regret_requires_limit_and_valid_input(self) -> None:
        d = self._decision("a", [self._cand("a", 0.1, 1.0)])
        # 閾値の省略は TypeError（既定値なし）
        with self.assertRaises(TypeError):
            sm.judge_safe_regret([d])  # type: ignore[call-arg]
        # 件数 0、負の閾値、bool の閾値、nan の閾値は ValueError
        with self.assertRaises(ValueError):
            sm.judge_safe_regret([], risk_limit=0.5)
        with self.assertRaises(ValueError):
            sm.judge_safe_regret([d], risk_limit=-0.1)
        with self.assertRaises(ValueError):
            sm.judge_safe_regret([d], risk_limit=True)
        with self.assertRaises(ValueError):
            sm.judge_safe_regret([d], risk_limit=float("nan"))

    # ---- 千日手依存 ----

    def test_repetition_dependency_detects_clear_alternative(self) -> None:
        # 局面 1: 千日手 rep（risk 0.1, u 0.0）を選ぶ。同程度に安全な push（risk 0.1, u 1.0）がある → 依存
        d1 = self._decision("rep", [self._cand("rep", 0.1, 0.0, True), self._cand("push", 0.1, 1.0, False)])
        # 局面 2: 千日手を選ぶが、代わりの手は危険度の差が tolerance を超える → 依存しない
        d2 = self._decision("rep", [self._cand("rep", 0.1, 0.0, True), self._cand("push", 0.5, 2.0, False)])
        # 局面 3: 千日手を選ぶが、代わりの有利さの差が margin 未満 → 依存しない
        d3 = self._decision("rep", [self._cand("rep", 0.1, 0.0, True), self._cand("push", 0.1, 0.2, False)])
        # 局面 4: 千日手でない手を選んだ → 千日手の対象外
        d4 = self._decision("push", [self._cand("rep", 0.1, 0.0, True), self._cand("push", 0.1, 1.0, False)])
        r = sm.judge_repetition_dependency([d1, d2, d3, d4], risk_tolerance=0.1, advantage_margin=0.5)
        self.assertEqual(r["n_decisions"], 4)
        self.assertEqual(r["n_repetition_chosen"], 3)
        self.assertEqual(r["n_dependent"], 1)
        self.assertAlmostEqual(r["rate"], 0.25)

    def test_repetition_is_normal_when_it_is_the_only_safe_choice(self) -> None:
        # 千日手が最も安全で、他の非千日手が明らかに危険なら依存としない（正常動作）
        d = self._decision("rep", [self._cand("rep", 0.0, 0.0, True), self._cand("push", 0.9, 5.0, False)])
        r = sm.judge_repetition_dependency([d], risk_tolerance=0.1, advantage_margin=0.5)
        self.assertEqual(r["n_repetition_chosen"], 1)
        self.assertEqual(r["n_dependent"], 0)
        self.assertEqual(r["rate"], 0.0)

    def test_repetition_requires_flag_and_thresholds(self) -> None:
        # is_repetition が無い候補は拒否する
        d = self._decision("a", [self._cand("a", 0.1, 1.0)])
        with self.assertRaises(ValueError):
            sm.judge_repetition_dependency([d], risk_tolerance=0.1, advantage_margin=0.5)
        ok = self._decision("a", [self._cand("a", 0.1, 1.0, False)])
        # 閾値の省略は TypeError
        with self.assertRaises(TypeError):
            sm.judge_repetition_dependency([ok], advantage_margin=0.5)  # type: ignore[call-arg]
        # 負の閾値は ValueError
        with self.assertRaises(ValueError):
            sm.judge_repetition_dependency([ok], risk_tolerance=-1.0, advantage_margin=0.5)

    # {
    #   "責務": {"test_long_game_is_not_penalized": "長期戦そのものを罰しないことを確かめる"},
    #   "処理": ["200 局面の安全な最良手で regret 0 を確かめる", "200 局面の千日手で依存 0 を確かめる"],
    #   "戻り値": "なし（unittest の検査）",
    #   "補足": ["手数が長いことだけで指標を悪化させない"]
    # }
    def test_long_game_is_not_penalized(self) -> None:
        # 長期戦そのものは罰しない: 200 局面すべてで安全な最良手を選ぶ → regret は 0、依存もない
        long_safe = [self._decision("a", [self._cand("a", 0.1, 1.0), self._cand("b", 0.2, 0.5)]) for _ in range(200)]
        r = sm.judge_safe_regret(long_safe, risk_limit=0.5)
        self.assertEqual(r["n_scored"], 200)
        self.assertEqual(r["mean_regret"], 0.0)
        self.assertEqual(r["max_regret"], 0.0)
        # 200 局面で千日手を選ぶが、代わりの非千日手が同程度に有利でない → 依存しない
        long_rep = [self._decision("rep", [self._cand("rep", 0.1, 0.0, True), self._cand("push", 0.1, 0.2, False)]) for _ in range(200)]
        d = sm.judge_repetition_dependency(long_rep, risk_tolerance=0.1, advantage_margin=0.5)
        self.assertEqual(d["n_repetition_chosen"], 200)
        self.assertEqual(d["n_dependent"], 0)
        self.assertEqual(d["rate"], 0.0)

    # {
    #   "責務": {"test_repetition_alternative_that_is_also_repetition_is_not_a_clear_alternative": "千日手同士を非千日手の代案とみなさないことを確かめる"},
    #   "処理": ["代案も千日手の局面を作る", "依存が 0 であることを確かめる"],
    #   "戻り値": "なし（unittest の検査）",
    #   "補足": ["代案が千日手なら依存としない"]
    # }
    def test_repetition_alternative_that_is_also_repetition_is_not_a_clear_alternative(self) -> None:
        # 代わりの手も千日手なら、非千日手の代案とはみなさず依存としない
        d = self._decision("rep", [self._cand("rep", 0.1, 0.0, True), self._cand("rep2", 0.1, 3.0, True)])
        r = sm.judge_repetition_dependency([d], risk_tolerance=0.1, advantage_margin=0.5)
        self.assertEqual(r["n_repetition_chosen"], 1)
        self.assertEqual(r["n_dependent"], 0)

    # ---- 共通の入力検査 ----

    def test_invalid_decisions_are_rejected(self) -> None:
        bad_cases = [
            # chosen が候補に無い
            {"chosen": "x", "candidates": [self._cand("a", 0.1, 1.0)]},
            # 候補手の識別子が重複
            {"chosen": "a", "candidates": [self._cand("a", 0.1, 1.0), self._cand("a", 0.2, 0.5)]},
            # 危険度が nan
            {"chosen": "a", "candidates": [self._cand("a", float("nan"), 1.0)]},
            # 有利さが文字列
            {"chosen": "a", "candidates": [{"move": "a", "risk": 0.1, "utility": "1.0"}]},
            # 候補手が空
            {"chosen": "a", "candidates": []},
            # 判断が dict でない
            "not-a-dict",
        ]
        for case in bad_cases:
            with self.subTest(case=case):
                with self.assertRaises(ValueError):
                    sm.judge_safe_regret([case], risk_limit=0.5)  # type: ignore[list-item]


if __name__ == "__main__":
    unittest.main()
