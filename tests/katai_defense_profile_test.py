"""かたいやつ防御性能 Profile・Champion 昇格判定・固定ベンチマーク形式の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import copy
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "defense_metrics"))

import katai_defense_profile as kp  # noqa: E402

SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"


# {
#   "責務": {"_games": "結果・手数・悪化量を指定して対局記録の list を作る"},
#   "処理": ["結果の並びごとに対局記録を作る", "手数と悪化量は全対局で同じ値を使う"],
#   "引数": {"results": "勝敗の list", "plies": "全対局の手数", "drops": "全対局の悪化量の list"},
#   "戻り値": "対局記録の list",
#   "補足": ["テストの期待値を手計算できるように、値は固定する"]
# }
def _games(results: list[str], plies: int, drops: list[int]) -> list[dict]:
    return [{"result": r, "plies": plies, "eval_drops": list(drops)} for r in results]


# {
#   "責務": {"KataiDefenseProfileTest": "防御性能 Profile・昇格判定・ベンチマーク形式の検査を確かめる"},
#   "処理": ["昇格・据え置き・追加対局の各決定を手計算の値で確かめる", "Profile と文書の不正入力を拒否することを確かめる"],
#   "補足": ["対局数の下限は検査を小さくするため 10 にする（既定は 100）"]
# }
class KataiDefenseProfileTest(unittest.TestCase):
    # {
    #   "責務": {"_profile": "検査用の Profile（対局数の下限 10）を作る"},
    #   "戻り値": "DefenseProfile",
    #   "補足": ["他の閾値は既定値のまま使う"]
    # }
    @staticmethod
    def _profile() -> kp.DefenseProfile:
        return kp.DefenseProfile(min_games=10)

    # {
    #   "責務": {"test_promote_when_all_criteria_pass": "全項目が合格すれば promote になることを確かめる"},
    #   "処理": ["候補の得点率 0.7、生存手数 50 対 公式 40 を比べる", "重大悪手と壊滅的悪手は両者とも 0 にする"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_promote_when_all_criteria_pass(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0, 10])
        cand = _games(["win"] * 7 + ["loss"] * 3, 50, [0, 10])
        result = kp.evaluate_promotion(champ, cand, self._profile())
        self.assertEqual(result["decision"], "promote")
        self.assertAlmostEqual(result["candidate"]["score_rate"], 0.7)
        self.assertTrue(all(c["passed"] for c in result["criteria"]))

    # {
    #   "責務": {"test_keep_when_major_blunder_worsens": "重大悪手率が公式より悪化すれば据え置きになることを確かめる"},
    #   "処理": ["候補の全対局に悪化量 400 の手を入れる", "重大悪手率が 0 から上がることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_keep_when_major_blunder_worsens(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0, 10])
        cand = _games(["win"] * 7 + ["loss"] * 3, 50, [400, 0])
        result = kp.evaluate_promotion(champ, cand, self._profile())
        self.assertEqual(result["decision"], "keep_champion")
        failed = [c["name"] for c in result["criteria"] if not c["passed"]]
        self.assertEqual(failed, ["major_blunder_rate"])

    # {
    #   "責務": {"test_needs_more_games_below_minimum": "対局数が下限未満なら追加対局になることを確かめる"},
    #   "処理": ["既定の下限 100 に対して 10 局の記録を渡す"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_needs_more_games_below_minimum(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0])
        cand = _games(["win"] * 10, 50, [0])
        result = kp.evaluate_promotion(champ, cand)
        self.assertEqual(result["decision"], "needs_more_games")

    # {
    #   "責務": {"test_keep_when_score_rate_is_low": "得点率が下限未満なら据え置きになることを確かめる"},
    #   "処理": ["候補の得点率を 0.4 にする"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_keep_when_score_rate_is_low(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0])
        cand = _games(["win"] * 4 + ["loss"] * 6, 50, [0])
        result = kp.evaluate_promotion(champ, cand, self._profile())
        self.assertEqual(result["decision"], "keep_champion")
        self.assertIn("score_rate", [c["name"] for c in result["criteria"] if not c["passed"]])

    # {
    #   "責務": {"test_keep_when_survival_not_measurable": "負けが無く生存手数を計測できない時は安全側に不合格になることを確かめる"},
    #   "処理": ["候補を全勝にして survival_length を None にする"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_keep_when_survival_not_measurable(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0])
        cand = _games(["win"] * 10, 50, [0])
        result = kp.evaluate_promotion(champ, cand, self._profile())
        self.assertEqual(result["decision"], "keep_champion")
        self.assertIn("survival_length", [c["name"] for c in result["criteria"] if not c["passed"]])

    # {
    #   "責務": {"test_keep_when_draw_rate_is_high": "引き分け率が上限を超えると据え置きになることを確かめる"},
    #   "処理": ["候補の引き分けを 6 局にし、得点率と生存手数は合格の範囲にする"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_keep_when_draw_rate_is_high(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0])
        cand = _games(["draw"] * 6 + ["win"] * 2 + ["loss"] * 2, 50, [0])
        result = kp.evaluate_promotion(champ, cand, self._profile())
        self.assertEqual(result["decision"], "keep_champion")
        self.assertEqual([c["name"] for c in result["criteria"] if not c["passed"]], ["draw_rate"])

    # {
    #   "責務": {"test_profile_rejects_invalid_values": "Profile の範囲外の値を拒否することを確かめる"},
    #   "処理": ["対局数 0、NaN、bool、負の許容悪化幅を渡す"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_profile_rejects_invalid_values(self) -> None:
        with self.assertRaises(ValueError):
            kp.DefenseProfile(min_games=0)
        with self.assertRaises(ValueError):
            kp.DefenseProfile(min_score_rate=float("nan"))
        with self.assertRaises(ValueError):
            kp.DefenseProfile(min_games=True)
        with self.assertRaises(ValueError):
            kp.DefenseProfile(max_major_blunder_regression=-0.1)

    # {
    #   "責務": {"test_profile_round_trip": "Profile を文書にして復元すると同じ値になることを確かめる"},
    #   "処理": ["既定の Profile を文書にし、復元して比べる", "未知のキーを足した文書を拒否する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_profile_round_trip(self) -> None:
        profile = kp.DefenseProfile(min_games=50)
        doc = kp.profile_to_dict(profile)
        self.assertEqual(kp.profile_from_dict(doc), profile)
        doc["extra"] = 1
        with self.assertRaises(ValueError):
            kp.profile_from_dict(doc)

    # {
    #   "責務": {"test_report_lists_decision_and_unimplemented": "回帰レポートに決定と未実装の指標が含まれることを確かめる"},
    #   "処理": ["昇格の判定を作ってレポートにする", "決定の行と未実装の指標名を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_report_lists_decision_and_unimplemented(self) -> None:
        champ = _games(["win"] * 5 + ["loss"] * 5, 40, [0, 10])
        cand = _games(["win"] * 7 + ["loss"] * 3, 50, [0, 10])
        text = kp.build_regression_report(kp.evaluate_promotion(champ, cand, self._profile()))
        self.assertIn("決定: promote", text)
        self.assertIn("false_negative_rate", text)
        self.assertIn("#198", text)

    # {
    #   "責務": {"test_benchmark_set_accepts_valid_doc": "正しいベンチマーク局面の文書を受け入れることを確かめる"},
    #   "処理": ["2 局面の文書を検査し、内容が保たれることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_benchmark_set_accepts_valid_doc(self) -> None:
        doc = self._benchmark(
            [
                {"id": "b-001", "category": "normal", "sfen": SFEN},
                {"id": "b-002", "category": "winning_but_risky", "sfen": SFEN},
            ]
        )
        normalized = kp.validate_benchmark_set(doc)
        self.assertEqual(len(normalized["positions"]), 2)

    # {
    #   "責務": {"test_benchmark_set_rejects_invalid_doc": "ベンチマーク局面の不正な文書を拒否することを確かめる"},
    #   "処理": ["id の重複、未知の分類、制御文字、空の sfen、空の局面一覧、形式違いを順に渡す"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_benchmark_set_rejects_invalid_doc(self) -> None:
        dup = self._benchmark(
            [
                {"id": "b-001", "category": "normal", "sfen": SFEN},
                {"id": "b-001", "category": "normal", "sfen": SFEN},
            ]
        )
        bad_category = self._benchmark([{"id": "b-001", "category": "unknown", "sfen": SFEN}])
        control = self._benchmark([{"id": "b-001", "category": "normal", "sfen": SFEN + "\n"}])
        empty_sfen = self._benchmark([{"id": "b-001", "category": "normal", "sfen": ""}])
        empty_list = self._benchmark([])
        wrong_format = copy.deepcopy(self._benchmark([{"id": "b-001", "category": "normal", "sfen": SFEN}]))
        wrong_format["format"] = "other"
        for doc in (dup, bad_category, control, empty_sfen, empty_list, wrong_format):
            with self.subTest(doc=doc):
                with self.assertRaises(ValueError):
                    kp.validate_benchmark_set(doc)

    # {
    #   "責務": {"_benchmark": "固定の形式でベンチマーク局面の文書を作る"},
    #   "引数": {"positions": "局面の list"},
    #   "戻り値": "ベンチマーク局面の文書（dict）",
    #   "補足": ["形式名と版はモジュールの定数に合わせる"]
    # }
    @staticmethod
    def _benchmark(positions: list[dict]) -> dict:
        return {"format": kp.BENCHMARK_FORMAT, "version": kp.BENCHMARK_VERSION, "positions": positions}


if __name__ == "__main__":
    unittest.main()
