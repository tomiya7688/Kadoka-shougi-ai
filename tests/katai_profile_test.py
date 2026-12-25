"""かたいやつ 防御性能 Profile の検査（標準ライブラリの unittest のみを使う）。

検査用の閾値・下限・上限は検査のための値であり、運用の値ではありません（運用値は実測後に決める）。
"""

from __future__ import annotations

import copy
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "katai_profile"))

import katai_profile as kp  # noqa: E402


# {
#   "責務": {"KataiProfileTest": "Profile・ベンチマーク形式・昇格判定・レポートの振る舞いを確かめる"},
#   "処理": ["正しい Profile と局面集合を受け入れる", "不正な形式を拒否する", "指標から昇格判定を決める"],
#   "補足": ["閾値・下限・上限は検査用の値（運用値ではない）"]
# }
class KataiProfileTest(unittest.TestCase):
    # {
    #   "責務": {"_profile": "検査用の正しい Profile を作る"},
    #   "処理": ["閾値 300 と 1000 を使う", "重大悪手と catastrophic は悪化を許さない", "過剰防御と千日手の上限を 0.5 とする"],
    #   "戻り値": "Profile の dict",
    #   "補足": ["上限 0.5 は検査用の値"]
    # }
    def _profile(self) -> dict:
        return {
            "format": "kadoka.katai_evaluation_profile",
            "version": 1,
            "profile_id": "katai-defense-test",
            "benchmark_set_id": "katai-bench-test",
            "thresholds": {"major_cp": 300, "catastrophic_cp": 1000},
            "min_games": 2,
            "safety_rules": [
                {"metric": "major_blunder_rate", "max_worsening": 0.0},
                {"metric": "catastrophic_rate", "max_worsening": 0.0},
            ],
            "ceilings": {"over_defense_rate": 0.5, "draw_rate": 0.5},
            "improvement": {"min_gains": {"elo": 10.0, "survival_length": 5.0}},
        }

    # {
    #   "責務": {"_benchmark": "6 カテゴリをすべて含む固定局面集合を作る"},
    #   "処理": ["カテゴリごとに 1 局面ずつ作る", "sfen は検査用の文字列を使う"],
    #   "戻り値": "局面集合の dict",
    #   "補足": ["sfen の中身は局面の合法性を見ない検査用の文字列"]
    # }
    def _benchmark(self) -> dict:
        return {
            "format": "kadoka.katai_benchmark_set",
            "version": 1,
            "set_id": "katai-bench-test",
            "positions": [
                {"id": f"p{i}", "category": category, "sfen": f"sfen-test-{i}"}
                for i, category in enumerate(kp.BENCHMARK_CATEGORIES)
            ],
        }

    # {
    #   "責務": {"_metrics": "判定用の指標 dict を作る"},
    #   "処理": ["安全指標を 0 にする", "勝率・Elo・生存手数を引数で受け取る"],
    #   "引数": {"elo": "Elo", "win_rate": "勝率", "n_games": "対局数", "catastrophic": "catastrophic_rate"},
    #   "戻り値": "指標 dict",
    #   "補足": ["過剰防御率は判定の上限を満たす 0.1 とする"]
    # }
    def _metrics(
        self,
        elo: float,
        win_rate: float,
        n_games: int = 10,
        catastrophic: float = 0.0,
        major: float = 0.0,
        survival: float = 20.0,
    ) -> dict:
        return {
            "n_games": n_games,
            "win_rate": win_rate,
            "major_blunder_rate": major,
            "catastrophic_rate": catastrophic,
            "survival_length": survival,
            "draw_rate": 0.0,
            "over_defense_rate": 0.1,
            "elo": elo,
        }

    def test_valid_profile_is_accepted_and_copied(self) -> None:
        doc = self._profile()
        loaded = kp.load_profile(doc)
        self.assertEqual(loaded, doc)
        self.assertIsNot(loaded, doc)

    def test_profile_rejects_invalid_values(self) -> None:
        cases = {
            "missing_required_rule": lambda d: d["safety_rules"].pop(0),
            "unknown_metric": lambda d: d["safety_rules"].append({"metric": "x", "max_worsening": 0.0}),
            "win_rate_as_improvement": lambda d: d["improvement"]["min_gains"].update({"win_rate": 0.0}),
            "catastrophic_below_major": lambda d: d["thresholds"].update({"catastrophic_cp": 100}),
            "nan_ceiling": lambda d: d["ceilings"].update({"draw_rate": float("nan")}),
            "bool_min_games": lambda d: d.update({"min_games": True}),
            "unknown_top_key": lambda d: d.update({"extra": 1}),
        }
        for name, mutate in cases.items():
            with self.subTest(case=name):
                doc = self._profile()
                mutate(doc)
                with self.assertRaises(ValueError):
                    kp.load_profile(doc)

    def test_benchmark_set_requires_all_categories(self) -> None:
        normalized, digest = kp.load_benchmark_set(self._benchmark())
        self.assertEqual(len(digest), 64)
        _, digest_again = kp.load_benchmark_set(copy.deepcopy(normalized))
        self.assertEqual(digest, digest_again)

        doc = self._benchmark()
        doc["positions"] = [p for p in doc["positions"] if p["category"] != "all_candidates_bad"]
        with self.assertRaises(ValueError):
            kp.load_benchmark_set(doc)

    def test_benchmark_set_rejects_duplicate_id_and_control_char(self) -> None:
        doc = self._benchmark()
        doc["positions"][1]["id"] = doc["positions"][0]["id"]
        with self.assertRaises(ValueError):
            kp.load_benchmark_set(doc)

        doc = self._benchmark()
        doc["positions"][0]["sfen"] = "sfen\tbad"
        with self.assertRaises(ValueError):
            kp.load_benchmark_set(doc)

    def test_win_rate_alone_does_not_promote(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1500.0, win_rate=0.9)
        result = kp.judge_candidate(champion, candidate, profile)
        self.assertEqual(result["decision"], "keep_champion")

    def test_more_blunders_block_promotion_even_with_higher_win_rate(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1600.0, win_rate=0.9, catastrophic=0.1)
        result = kp.judge_candidate(champion, candidate, profile)
        self.assertEqual(result["decision"], "keep_champion")
        failed = [c["name"] for c in result["checks"] if not c["passed"]]
        self.assertIn("safety:catastrophic_rate", failed)

    def test_safe_candidate_with_elo_gain_is_promoted(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1520.0, win_rate=0.6)
        result = kp.judge_candidate(champion, candidate, profile)
        self.assertEqual(result["decision"], "promote")

    def test_too_few_games_needs_more_games(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1600.0, win_rate=0.9, n_games=1)
        result = kp.judge_candidate(champion, candidate, profile)
        self.assertEqual(result["decision"], "needs_more_games")

    def test_missing_metric_is_rejected(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1600.0, win_rate=0.9)
        del candidate["catastrophic_rate"]
        with self.assertRaises(ValueError):
            kp.judge_candidate(champion, candidate, profile)

    def test_katai_metrics_from_known_games(self) -> None:
        games = [
            {"result": "win", "plies": 10, "eval_drops": [0, 0]},
            {"result": "loss", "plies": 20, "eval_drops": [400, 1200]},
            {"result": "draw", "plies": 30, "eval_drops": [0]},
        ]
        metrics = kp.katai_metrics(games, major_cp=300, catastrophic_cp=1000)
        self.assertEqual(metrics["n_games"], 3)
        self.assertAlmostEqual(metrics["win_rate"], 1 / 3)
        self.assertAlmostEqual(metrics["major_blunder_rate"], 2 / 5)
        self.assertAlmostEqual(metrics["catastrophic_rate"], 1 / 3)
        self.assertEqual(metrics["survival_length"], 20.0)
        self.assertAlmostEqual(metrics["draw_rate"], 1 / 3)

    def test_regression_report_contains_decision_and_digest(self) -> None:
        profile = kp.load_profile(self._profile())
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        candidate = self._metrics(elo=1520.0, win_rate=0.6)
        report = kp.regression_report(champion, candidate, profile, "abc123")
        self.assertIn("**promote**", report)
        self.assertIn("abc123", report)
        self.assertIn("| safety:catastrophic_rate |", report)


    # {
    #   "責務": {"test_label_rates_count_flags": "局面ラベルから率を数えることを確かめる"},
    #   "処理": ["4 局面のフラグを作る", "2 指標の率が 1/4 と 2/4 になることを確かめる"],
    #   "補足": ["ラベルの定義は本テストの対象外（検査用の真偽値）"]
    # }
    def test_label_rates_count_flags(self) -> None:
        records = [
            {"over_defense_rate": True, "eval_collapse_rate": True},
            {"over_defense_rate": False, "eval_collapse_rate": True},
            {"over_defense_rate": False, "eval_collapse_rate": False},
            {"over_defense_rate": False, "eval_collapse_rate": False},
        ]
        rates = kp.label_rates(records, ("over_defense_rate", "eval_collapse_rate"))
        self.assertAlmostEqual(rates["over_defense_rate"], 1 / 4)
        self.assertAlmostEqual(rates["eval_collapse_rate"], 2 / 4)

    # {
    #   "責務": {"test_label_rates_reject_bad_input": "欠損・非 bool・空・未知指標を拒否することを確かめる"},
    #   "処理": ["空の記録を拒否する", "フラグの欠けた記録を拒否する", "bool でない値を拒否する", "未知の指標を拒否する"],
    #   "補足": ["欠損を 0 と見なさないことを確かめる"]
    # }
    def test_label_rates_reject_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            kp.label_rates([], ("over_defense_rate",))
        with self.assertRaises(ValueError):
            kp.label_rates([{}], ("over_defense_rate",))
        with self.assertRaises(ValueError):
            kp.label_rates([{"over_defense_rate": 1}], ("over_defense_rate",))
        with self.assertRaises(ValueError):
            kp.label_rates([{"elo": True}], ("elo",))

    # {
    #   "責務": {"test_label_metric_blocks_promotion_when_worse": "ラベル由来の安全指標が悪化した候補を昇格させないことを確かめる"},
    #   "処理": ["安全規則に偽陰性率を加えた Profile を作る", "候補のラベル率を悪くする", "keep_champion になることを確かめる"],
    #   "補足": ["Elo は十分に上がっている条件で、安全指標だけが判定を止めることを示す"]
    # }
    def test_label_metric_blocks_promotion_when_worse(self) -> None:
        doc = self._profile()
        doc["safety_rules"].append({"metric": "catastrophic_false_negative_rate", "max_worsening": 0.0})
        profile = kp.load_profile(doc)
        champion = self._metrics(elo=1500.0, win_rate=0.5)
        champion.update(
            kp.label_rates([{"catastrophic_false_negative_rate": False}] * 4, ("catastrophic_false_negative_rate",))
        )
        candidate = self._metrics(elo=1600.0, win_rate=0.7)
        candidate.update(
            kp.label_rates(
                [{"catastrophic_false_negative_rate": True}, {"catastrophic_false_negative_rate": False}],
                ("catastrophic_false_negative_rate",),
            )
        )
        result = kp.judge_candidate(champion, candidate, profile)
        self.assertEqual(result["decision"], "keep_champion")
        failed = [c["name"] for c in result["checks"] if not c["passed"]]
        self.assertIn("safety:catastrophic_false_negative_rate", failed)

    # {
    #   "責務": "league の rating store 文書から最新 Rating を取り出す振る舞いを確かめる",
    #   "補足": ["文書は tools/ai_league の書式（tab 区切り、LF 終端）に合わせて手で作る"]
    # }
    def test_league_elo_uses_latest_rating_of_participant(self) -> None:
        doc = (
            "kadoka.rating_store.v1\n"
            "P\tkatai\n"
            "P\tother\n"
            "P\tidle\n"
            "G\t1\tkatai\tother\tblack_win\t1516.0\t340.0\t1484.0\t340.0\n"
            "G\t2\tother\tkatai\tdraw\t1490.5\t339.0\t1510.25\t338.5\n"
        )
        self.assertEqual(kp.league_elo(doc, "katai"), 1510.25)
        self.assertEqual(kp.league_elo(doc, "other"), 1490.5)
        self.assertEqual(kp.league_elo(doc, "idle"), 1500.0)

    # {
    #   "責務": "league の rating store 文書の形式・連番・参加者の不備を拒否する",
    #   "補足": ["拒否は ValueError で行い、欠けた値を既定の Rating に置き換えない（参加者不在の場合を除く）"]
    # }
    def test_league_elo_rejects_bad_documents(self) -> None:
        good_line = "G\t1\tkatai\tother\tblack_win\t1516.0\t340.0\t1484.0\t340.0\n"
        bad_docs = {
            "unknown header": "kadoka.rating_store.v2\nP\tkatai\n",
            "no final LF": "kadoka.rating_store.v1\nP\tkatai",
            "blank line": "kadoka.rating_store.v1\nP\tkatai\n\n",
            "sequence gap": "kadoka.rating_store.v1\nP\tkatai\nP\tother\nG\t2\tkatai\tother\tdraw\t1500\t350\t1500\t350\n",
            "unknown result": "kadoka.rating_store.v1\nP\tkatai\nP\tother\nG\t1\tkatai\tother\twin\t1500\t350\t1500\t350\n",
            "nan rating": "kadoka.rating_store.v1\nP\tkatai\nP\tother\nG\t1\tkatai\tother\tdraw\tnan\t350\t1500\t350\n",
            "short G row": "kadoka.rating_store.v1\nP\tkatai\nP\tother\nG\t1\tkatai\tother\tdraw\n",
            "unknown row": "kadoka.rating_store.v1\nP\tkatai\nX\tfoo\n",
        }
        for label, text in bad_docs.items():
            with self.subTest(label=label):
                with self.assertRaises(ValueError):
                    kp.league_elo(text, "katai")
        # 参加者が文書に無い場合も既定値にせず拒否する
        with self.assertRaises(ValueError):
            kp.league_elo("kadoka.rating_store.v1\nP\tkatai\n" + good_line, "missing")


if __name__ == "__main__":
    unittest.main()
