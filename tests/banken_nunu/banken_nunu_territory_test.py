"""番犬ヌーヌーの Opening Territory / TerritoryTracker の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import familiarity_survey as fs  # noqa: E402


# {
#   "責務": {"BankenNunuTerritoryTest": "Opening Territory と TerritoryTracker の状態判定・信頼度・履歴を確かめる"},
#   "処理": ["縄張りの入力検査を確かめる", "正規経路と anchor の状態を確かめる", "逸脱後の信頼度による判定を確かめる", "追跡の履歴と ROUTE への復帰禁止を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、文字列の着手で検査する（ゲーム非依存の確認）"]
# }
class BankenNunuTerritoryTest(unittest.TestCase):
    # {
    #   "責務": {"_territory": "正規経路 2 本、anchor 1 つ、変化 1 本の縄張りを作る"},
    #   "処理": ["正規経路 a-b-c と a-b-d を置く", "anchor を P3 にする", "変化 a-x を許す", "上限を 4 手にする"],
    #   "戻り値": "OpeningTerritory"
    # }
    @staticmethod
    def _territory() -> bt.OpeningTerritory:
        return bt.OpeningTerritory(
            territory_id="t1",
            game_id="game_a",
            ruleset="rule_a",
            canonical_routes=(("a", "b", "c"), ("a", "b", "d")),
            anchor_positions=("P3",),
            allowed_variations=(("a", "x"),),
            max_opening_ply=4,
        )

    # {
    #   "責務": {"_obs": "観測を 1 つ作る"},
    #   "引数": {"position_id": "局面", "route": "着手の列", "distance": "anchor からの距離", "visits": "visit 回数", "equivalent": "同型の anchor 識別子"},
    #   "戻り値": "Observation"
    # }
    @staticmethod
    def _obs(
        position_id: str,
        route: tuple[str, ...],
        distance: int = 0,
        visits: int = 10,
        equivalent: frozenset[str] = frozenset(),
    ) -> bt.Observation:
        return bt.Observation(position_id, route, distance, visits, equivalent)

    # {
    #   "責務": {"test_territory_validation": "縄張りの空の入力と負の手数を拒否することを確かめる"},
    #   "処理": ["空の識別子を拒否する", "空の経路を拒否する", "負の上限手数を拒否する"]
    # }
    def test_territory_validation(self) -> None:
        with self.assertRaises(ValueError):
            bt.OpeningTerritory("", "g", "r", (("a",),), ("P",), (), 1)
        with self.assertRaises(ValueError):
            bt.OpeningTerritory("t", "g", "r", ((),), ("P",), (), 1)
        with self.assertRaises(ValueError):
            bt.OpeningTerritory("t", "g", "r", (("a",),), ("P",), (), -1)

    # {
    #   "責務": {"test_canonical_route_stays_in_route_state": "正規経路の上で anchor に届く前は ROUTE、届けば IN になることを確かめる"},
    #   "処理": ["途中の経路は ROUTE になる", "anchor の局面は IN になる"]
    # }
    def test_canonical_route_stays_in_route_state(self) -> None:
        territory = self._territory()
        policy = bt.FamiliarityPolicy()
        decision = bt.classify(territory, self._obs("P1", ("a",)), policy)
        self.assertIs(decision.state, bt.TerritoryState.ROUTE)
        self.assertIs(decision.match_kind, bt.MatchKind.EXACT_ROUTE)
        decision = bt.classify(territory, self._obs("P3", ("a", "b", "c")), policy)
        self.assertIs(decision.state, bt.TerritoryState.IN_TERRITORY)
        self.assertIs(decision.match_kind, bt.MatchKind.EXACT_POSITION)

    # {
    #   "責務": {"test_transposition_reaches_anchor_on_route": "同型へ合流した anchor は TRANSPOSITION として IN になることを確かめる"},
    #   "処理": ["同型の anchor id を渡す", "IN と TRANSPOSITION になることを見る"],
    #   "補足": ["同型の判定そのもの（SFEN 等）は分割 2 の範囲のため、ここでは結果の受け取りだけを検査する"]
    # }
    def test_transposition_reaches_anchor_on_route(self) -> None:
        decision = bt.classify(
            self._territory(),
            self._obs("Q9", ("a", "b", "d"), equivalent=frozenset({"P3"})),
            bt.FamiliarityPolicy(),
        )
        self.assertIs(decision.state, bt.TerritoryState.IN_TERRITORY)
        self.assertIs(decision.match_kind, bt.MatchKind.TRANSPOSITION)

    # {
    #   "責務": {"test_familiarity_score_by_hand": "手計算の信頼度 score（距離 1・visit 5）が 0.375 になることを確かめる"},
    #   "処理": ["距離 1 の分 0.75 を確かめる", "visit 5 の分 0.5 を確かめる", "積 0.375 を確かめる"]
    # }
    def test_familiarity_score_by_hand(self) -> None:
        policy = bt.FamiliarityPolicy(high_threshold=0.8, low_threshold=0.4, max_distance=4, min_coverage=10)
        self.assertEqual(bt.familiarity_score(1, 5, policy), 0.375)
        self.assertEqual(bt.familiarity_score(0, 100, policy), 1.0)
        self.assertEqual(bt.familiarity_score(9, 100, policy), 0.0)
        with self.assertRaises(ValueError):
            bt.familiarity_score(-1, 0, policy)

    # {
    #   "責務": {"test_deviation_with_high_familiarity_continues": "逸脱後も信頼度が高ければ NEAR として専門を続けることを確かめる"},
    #   "処理": ["逸脱の経路で距離 0・visit 十分の観測を渡す", "NEAR で比較なしになることを見る"]
    # }
    def test_deviation_with_high_familiarity_continues(self) -> None:
        decision = bt.classify(
            self._territory(), self._obs("Q1", ("z",), distance=0, visits=10), bt.FamiliarityPolicy()
        )
        self.assertIs(decision.state, bt.TerritoryState.NEAR_TERRITORY)
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.HIGH)
        self.assertFalse(decision.fallback_comparison)

    # {
    #   "責務": {"test_deviation_with_medium_requests_comparison": "逸脱後で信頼度が中程度なら NEAR で fallback 比較を要求することを確かめる"},
    #   "処理": ["距離 1・visit 5 の観測で score 0.375 を作る", "しきい値を 0.3 と 0.8 にして MEDIUM にする", "NEAR と比較フラグを見る"]
    # }
    def test_deviation_with_medium_requests_comparison(self) -> None:
        policy = bt.FamiliarityPolicy(high_threshold=0.8, low_threshold=0.3)
        decision = bt.classify(self._territory(), self._obs("Q1", ("z",), distance=1, visits=5), policy)
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.MEDIUM)
        self.assertIs(decision.state, bt.TerritoryState.NEAR_TERRITORY)
        self.assertTrue(decision.fallback_comparison)

    # {
    #   "責務": {"test_deviation_with_low_familiarity_is_out": "逸脱後で信頼度が低ければ OUT になることを確かめる"},
    #   "処理": ["距離が上限を超える観測を渡す", "OUT になることを見る"]
    # }
    def test_deviation_with_low_familiarity_is_out(self) -> None:
        decision = bt.classify(
            self._territory(), self._obs("Q1", ("z",), distance=9, visits=50), bt.FamiliarityPolicy()
        )
        self.assertIs(decision.state, bt.TerritoryState.OUT_OF_TERRITORY)
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.LOW)

    # {
    #   "責務": {"test_route_beyond_max_ply_is_not_route": "上限手数を超えた正規経路は ROUTE として扱わないことを確かめる"},
    #   "処理": ["上限 2 手の縄張りを作る", "正規経路の 3 手目を渡す", "ROUTE にならないことを見る"]
    # }
    def test_route_beyond_max_ply_is_not_route(self) -> None:
        short = bt.OpeningTerritory("t2", "game_a", "rule_a", (("a", "b", "c"),), ("P3",), (), 2)
        decision = bt.classify(short, self._obs("P9", ("a", "b", "c"), distance=9, visits=50), bt.FamiliarityPolicy())
        self.assertIsNot(decision.state, bt.TerritoryState.ROUTE)
        self.assertIs(decision.state, bt.TerritoryState.OUT_OF_TERRITORY)

    # {
    #   "責務": {"test_tracker_records_history": "追跡が観測ごとの判定を順に履歴へ積むことを確かめる"},
    #   "処理": ["ROUTE の観測を 1 つ渡す", "逸脱の観測を 1 つ渡す", "履歴が 2 件で、最後が OUT になることを見る"]
    # }
    def test_tracker_records_history(self) -> None:
        tracker = bt.TerritoryTracker(self._territory())
        tracker.observe(self._obs("P1", ("a",)))
        last = tracker.observe(self._obs("Q1", ("a", "z"), distance=9, visits=50))
        self.assertEqual(len(tracker.history), 2)
        self.assertIs(last.state, bt.TerritoryState.OUT_OF_TERRITORY)

    # {
    #   "責務": {"test_tracker_never_returns_to_route": "逸脱の後に、正規経路の局面へ戻ると RuntimeError になることを確かめる"},
    #   "処理": ["ROUTE・逸脱 OUT の順に観測を渡す", "同じ正規経路の接頭辞へ戻す観測を渡す", "RuntimeError になることを見る"],
    #   "エラー": {"RuntimeError": "期待どおり、逸脱後の ROUTE 復帰を拒否する"}
    # }
    def test_tracker_never_returns_to_route(self) -> None:
        tracker = bt.TerritoryTracker(self._territory())
        tracker.observe(self._obs("P1", ("a",)))
        tracker.observe(self._obs("Q1", ("a", "z"), distance=9, visits=50))
        with self.assertRaises(RuntimeError):
            tracker.observe(self._obs("P1", ("a",)))
        self.assertEqual(len(tracker.history), 2)

    # {
    #   "責務": {"test_route_after_anchor_on_route_is_allowed": "正規経路で anchor に到達した後、経路の先の局面で ROUTE が出ても例外にならないことを確かめる"},
    #   "処理": ["正規経路 a-b-c の anchor P3 で IN にする", "同じ正規経路上の別の枝 a-b-d の未到達局面を渡す", "ROUTE になり、例外にならないことを見る"],
    #   "補足": ["逸脱していないので、IN の後に ROUTE が出ても不変条件の違反ではない"]
    # }
    def test_route_after_anchor_on_route_is_allowed(self) -> None:
        tracker = bt.TerritoryTracker(self._territory())
        first = tracker.observe(self._obs("P3", ("a", "b", "c")))
        self.assertIs(first.state, bt.TerritoryState.IN_TERRITORY)
        second = tracker.observe(self._obs("Q2", ("a", "b", "d")))
        self.assertIs(second.state, bt.TerritoryState.ROUTE)
        self.assertEqual(len(tracker.history), 2)

    # {
    #   "責務": {"test_route_after_deviation_raises": "逸脱の判定（OUT）の後に ROUTE が出たら RuntimeError になることを確かめる"},
    #   "処理": ["正規経路の観測の後に逸脱の観測（OUT）を渡す", "正規経路の局面（ROUTE 相当）を渡す", "RuntimeError になることを見る"],
    #   "エラー": {"RuntimeError": "逸脱後に ROUTE が出たとき"}
    # }
    def test_route_after_deviation_raises(self) -> None:
        tracker = bt.TerritoryTracker(self._territory())
        tracker.observe(self._obs("P1", ("a",)))
        deviated = tracker.observe(self._obs("Q1", ("a", "z"), distance=9, visits=50))
        self.assertIs(deviated.state, bt.TerritoryState.OUT_OF_TERRITORY)
        with self.assertRaises(RuntimeError):
            tracker.observe(self._obs("Q2", ("a", "b")))
        self.assertEqual(len(tracker.history), 2)


# {
#   "責務": {"FamiliaritySurveyTest": "familiarity の境界の実測集計（familiarity_survey）の計算と入力検査を確かめる"},
#   "処理": ["段階ごとの件数と平均を手計算と比べる", "単調性の判定を確かめる", "空の観測と入力の誤りを確かめる"],
#   "補足": ["期待値は手計算で書く（既定の FamiliarityPolicy で、距離 0・1・3 と visit 10・20 を使う）"]
# }
class FamiliaritySurveyTest(unittest.TestCase):
    # {
    #   "責務": {"_samples": "段階 HIGH・MEDIUM・LOW に 1 件以上ずつ入る観測の列を作る"},
    #   "処理": ["距離 0・visit 10 は score 1.0（HIGH）", "距離 1・visit 10 は score 0.75（MEDIUM）", "距離 3・visit 10 は score 0.25（LOW）", "距離 0・visit 20 も HIGH"],
    #   "引数": {"low_outcome": "LOW の観測の専門の優位"},
    #   "戻り値": "SurveySample の列"
    # }
    @staticmethod
    def _samples(low_outcome: float) -> list[fs.SurveySample]:
        return [
            fs.SurveySample(0, 10, 0.5),
            fs.SurveySample(0, 20, 0.7),
            fs.SurveySample(1, 10, 0.2),
            fs.SurveySample(3, 10, low_outcome),
        ]

    # {
    #   "責務": {"test_survey_counts_and_means": "段階ごとの件数と平均を手計算と比べ、単調な境界を OK と判定することを確かめる"},
    #   "処理": ["HIGH は件数 2・平均 0.6", "MEDIUM は件数 1・平均 0.2", "LOW は件数 1・平均 -0.3", "ordered が True になる"]
    # }
    def test_survey_counts_and_means(self) -> None:
        report = fs.survey_familiarity(self._samples(-0.3), bt.FamiliarityPolicy())
        counts = {summary.level: (summary.count, summary.mean_outcome) for summary in report.levels}
        self.assertEqual(counts[bt.FamiliarityLevel.HIGH], (2, 0.6))
        self.assertEqual(counts[bt.FamiliarityLevel.MEDIUM], (1, 0.2))
        self.assertEqual(counts[bt.FamiliarityLevel.LOW], (1, -0.3))
        self.assertTrue(report.comparable)
        self.assertTrue(report.ordered)

    # {
    #   "責務": {"test_survey_detects_non_monotone_boundary": "LOW の平均が MEDIUM を超える時は ordered が False になることを確かめる"},
    #   "処理": ["LOW の専門の優位を 0.9 にする", "ordered が False、comparable は True になる"]
    # }
    def test_survey_detects_non_monotone_boundary(self) -> None:
        report = fs.survey_familiarity(self._samples(0.9), bt.FamiliarityPolicy())
        self.assertTrue(report.comparable)
        self.assertFalse(report.ordered)

    # {
    #   "責務": {"test_survey_empty_is_not_comparable": "観測が空でも例外にせず、平均を None として比べられないと返すことを確かめる"},
    #   "処理": ["空の列で集計する", "comparable と ordered は False、平均は None"]
    # }
    def test_survey_empty_is_not_comparable(self) -> None:
        report = fs.survey_familiarity([], bt.FamiliarityPolicy())
        self.assertFalse(report.comparable)
        self.assertFalse(report.ordered)
        self.assertTrue(all(summary.count == 0 and summary.mean_outcome is None for summary in report.levels))

    # {
    #   "責務": {"test_sample_validation": "範囲外の距離・visit・outcome と、有限でない outcome を拒否することを確かめる"},
    #   "処理": ["距離と visit が負なら ValueError", "outcome が 1.5 や nan なら ValueError"]
    # }
    def test_sample_validation(self) -> None:
        with self.assertRaises(ValueError):
            fs.SurveySample(-1, 0, 0.0)
        with self.assertRaises(ValueError):
            fs.SurveySample(0, -1, 0.0)
        with self.assertRaises(ValueError):
            fs.SurveySample(0, 0, 1.5)
        with self.assertRaises(ValueError):
            fs.SurveySample(0, 0, float("nan"))

    # {
    #   "責務": {"test_parse_sample_line": "JSON Lines の 1 行を観測にし、項目の欠落と型の誤りを拒否することを確かめる"},
    #   "処理": ["正しい行は観測になる", "項目が足りない行は ValueError", "bool の距離と JSON として不正な行は ValueError"]
    # }
    def test_parse_sample_line(self) -> None:
        self.assertEqual(
            fs.parse_sample_line('{"distance": 1, "coverage_visits": 10, "outcome": 0.25}'),
            fs.SurveySample(1, 10, 0.25),
        )
        with self.assertRaises(ValueError):
            fs.parse_sample_line('{"distance": 1, "outcome": 0.25}')
        with self.assertRaises(ValueError):
            fs.parse_sample_line('{"distance": true, "coverage_visits": 10, "outcome": 0.25}')
        with self.assertRaises(ValueError):
            fs.parse_sample_line("not json")

    # {
    #   "責務": {"test_main_writes_json_and_rejects_bad_input": "CLI の入口が正しい JSON Lines で 0、不正な行で 1 を返すことを確かめる"},
    #   "処理": ["正しい 3 行のファイルで終了コード 0 と段階の件数を見る", "不正な行のファイルで終了コード 1 を見る"]
    # }
    def test_main_writes_json_and_rejects_bad_input(self) -> None:
        good = [
            '{"distance": 0, "coverage_visits": 10, "outcome": 0.5}',
            '{"distance": 1, "coverage_visits": 10, "outcome": 0.2}',
            '{"distance": 3, "coverage_visits": 10, "outcome": -0.3}',
        ]
        with tempfile.TemporaryDirectory() as tmp:
            good_path = Path(tmp) / "good.jsonl"
            good_path.write_text("\n".join(good) + "\n", encoding="utf-8")
            bad_path = Path(tmp) / "bad.jsonl"
            bad_path.write_text("not json\n", encoding="utf-8")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = fs.main([str(good_path)])
            self.assertEqual(code, 0)
            result = json.loads(out.getvalue())
            self.assertTrue(result["ordered"])
            self.assertEqual([level["count"] for level in result["levels"]], [1, 1, 1])
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(fs.main([str(bad_path)]), 1)
            self.assertIn("入力の誤り", err.getvalue())

    # {
    #   "責務": {"test_cli_runs_with_isolated_python": "python3 -I で直接起動した実測の CLI が合成データを読み、単調性を OK と返すことを確かめる"},
    #   "処理": ["単調な 3 件の合成 JSON Lines を一時ファイルに書く", "sys.executable -I で familiarity_survey.py を起動する", "終了コード 0 と ordered の True を確かめる"],
    #   "補足": ["-I では実行ファイルの場所が import に入らないため、この検査で部品の読み込みを確かめる（#513）"]
    # }
    def test_cli_runs_with_isolated_python(self) -> None:
        import subprocess

        samples = [
            {"distance": 0, "coverage_visits": 20, "outcome": 0.5},
            {"distance": 1, "coverage_visits": 10, "outcome": 0.1},
            {"distance": 3, "coverage_visits": 10, "outcome": -0.4},
        ]
        script = REPO / "tools" / "banken_nunu" / "familiarity_survey.py"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "survey.jsonl"
            path.write_text("".join(json.dumps(s) + "\n" for s in samples), encoding="utf-8")
            result = subprocess.run(
                [sys.executable, "-I", str(script), str(path)],
                capture_output=True,
                text=True,
                check=False,
            )
        self.assertEqual(result.returncode, 0, result.stderr)
        output = json.loads(result.stdout)
        self.assertTrue(output["ordered"])

    # {
    #   "責務": {"test_choose_thresholds_picks_max_separation": "適格な候補の中で HIGH - LOW の分離が最大の組を選び、同点は high が大きい組を選ぶことを確かめる"},
    #   "処理": ["段階の件数の下限を 1 にする（この検査では件数より規則を見る）", "high の候補 0.8 と 0.9、low の候補 0.4 で比べる", "分離は両方 0.9 なので high が大きい 0.9 を選ぶ"],
    #   "補足": ["手計算: HIGH の平均 0.6、MEDIUM の平均 0.2、LOW の平均 -0.3 で分離は 0.9（#513）"]
    # }
    def test_choose_thresholds_picks_max_separation(self) -> None:
        choice = fs.choose_thresholds(
            FamiliaritySurveyTest._samples(-0.3), [0.8, 0.9], [0.4], bt.FamiliarityPolicy(), 1
        )
        self.assertIsNotNone(choice.policy)
        self.assertEqual(choice.policy.high_threshold, 0.9)
        self.assertEqual(choice.policy.low_threshold, 0.4)
        self.assertAlmostEqual(choice.separation, 0.9)
        self.assertEqual(choice.rejected, ())

    # {
    #   "責務": {"test_choose_thresholds_rejects_small_levels_and_bad_pairs": "件数の下限・低い段階・low が high を超える組を採用せず、理由を残すことを確かめる"},
    #   "処理": ["件数の下限 2 では LOW が 1 件なので採用なし", "low が high を超える組は理由付きで rejected に入る", "採用なしは policy None・separation None"]
    # }
    def test_choose_thresholds_rejects_small_levels_and_bad_pairs(self) -> None:
        choice = fs.choose_thresholds(
            FamiliaritySurveyTest._samples(-0.3), [0.8], [0.4, 0.9], bt.FamiliarityPolicy(), 2
        )
        self.assertIsNone(choice.policy)
        self.assertIsNone(choice.separation)
        reasons = {(r.high, r.low): r.reason for r in choice.rejected}
        self.assertIn((0.8, 0.9), reasons)  # low が high を超える組は FamiliarityPolicy の検査で退ける
        self.assertIn((0.8, 0.4), reasons)  # 件数の下限 2 に届かない段階がある
        with self.assertRaises(ValueError):
            fs.choose_thresholds([], [0.8], [0.4], bt.FamiliarityPolicy(), 0)

    # {
    #   "責務": {"test_choose_thresholds_rejects_non_monotone": "境界の単調性が崩れる組は適格にせず、全て不適格なら採用なしになることを確かめる"},
    #   "処理": ["LOW の専門の優位を 0.9 にして単調性を崩す", "候補の組は不適格の理由 ordered 違反になり、採用なし"]
    # }
    def test_choose_thresholds_rejects_non_monotone(self) -> None:
        choice = fs.choose_thresholds(
            FamiliaritySurveyTest._samples(0.9), [0.8], [0.4], bt.FamiliarityPolicy(), 1
        )
        self.assertIsNone(choice.policy)
        self.assertEqual(len(choice.rejected), 1)
        self.assertIn("平均が保たれない", choice.rejected[0].reason)

    # {
    #   "責務": {"test_cli_decision_output": "CLI が候補を指定した時に decision を出し、片方だけの指定と不正な候補を 1 で返すことを確かめる"},
    #   "処理": ["正しい候補の指定で decision の採用と規則の文言を見る", "high だけの指定で終了コード 1", "数値でない候補で終了コード 1"]
    # }
    def test_cli_decision_output(self) -> None:
        good = [
            '{"distance": 0, "coverage_visits": 20, "outcome": 0.5}',
            '{"distance": 1, "coverage_visits": 10, "outcome": 0.2}',
            '{"distance": 3, "coverage_visits": 10, "outcome": -0.3}',
        ]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "good.jsonl"
            path.write_text("\n".join(good) + "\n", encoding="utf-8")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = fs.main([str(path), "--high-candidates", "0.8,0.9", "--low-candidates", "0.4", "--min-level-count", "1"])
            self.assertEqual(code, 0)
            decision = json.loads(out.getvalue())["decision"]
            self.assertEqual(decision["adopted"]["high"], 0.9)
            self.assertIn("HIGH の平均 - LOW の平均", decision["rule"])
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(fs.main([str(path), "--high-candidates", "0.8"]), 1)
                self.assertEqual(fs.main([str(path), "--high-candidates", "x", "--low-candidates", "0.4"]), 1)
            self.assertIn("入力の誤り", err.getvalue())


if __name__ == "__main__":
    unittest.main()
