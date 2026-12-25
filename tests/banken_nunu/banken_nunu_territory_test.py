"""番犬ヌーヌーの Opening Territory / TerritoryTracker の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402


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
        decision = bt.classify(self._territory(), self._obs("Q1", ("z",), distance=0, visits=10), bt.FamiliarityPolicy())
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
        decision = bt.classify(self._territory(), self._obs("Q1", ("z",), distance=9, visits=50), bt.FamiliarityPolicy())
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
    #   "責務": {"test_deviation_rejoining_anchor_with_high_is_in": "逸脱後も信頼度が高く、同型の anchor へ合流したら IN（TRANSPOSITION）になり、比較は不要なことを確かめる"},
    #   "処理": ["逸脱の経路で、同型の anchor P3 を equivalent として渡す", "IN と TRANSPOSITION になることを見る", "信頼度 HIGH と比較フラグ無しを見る"],
    #   "補足": ["同型の判定そのものは分割 2 の範囲のため、ここでは結果の受け取りだけを検査する（#202 の再合流の試験）"]
    # }
    def test_deviation_rejoining_anchor_with_high_is_in(self) -> None:
        decision = bt.classify(
            self._territory(),
            self._obs("Q5", ("z", "y"), distance=0, visits=10, equivalent=frozenset({"P3"})),
            bt.FamiliarityPolicy(),
        )
        self.assertIs(decision.state, bt.TerritoryState.IN_TERRITORY)
        self.assertIs(decision.match_kind, bt.MatchKind.TRANSPOSITION)
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.HIGH)
        self.assertFalse(decision.fallback_comparison)

    # {
    #   "責務": {"test_deviation_rejoining_anchor_with_medium_requests_comparison": "逸脱後で信頼度が中程度なら、anchor へ合流していても NEAR として比較を要求することを確かめる（#202 の再合流の試験）"},
    #   "処理": ["距離 1・visit 5 で MEDIUM にする", "同型の anchor P3 を渡す", "NEAR・NEAR の一致・比較フラグを見る"]
    # }
    def test_deviation_rejoining_anchor_with_medium_requests_comparison(self) -> None:
        policy = bt.FamiliarityPolicy(high_threshold=0.8, low_threshold=0.3)
        decision = bt.classify(
            self._territory(),
            self._obs("Q5", ("z",), distance=1, visits=5, equivalent=frozenset({"P3"})),
            policy,
        )
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.MEDIUM)
        self.assertIs(decision.state, bt.TerritoryState.NEAR_TERRITORY)
        self.assertIs(decision.match_kind, bt.MatchKind.NEAR)
        self.assertTrue(decision.fallback_comparison)

    # {
    #   "責務": {"test_deviation_rejoining_anchor_with_low_is_out": "逸脱後に anchor へ合流しても、信頼度が低ければ OUT になることを確かめる（#202 の再合流の試験）"},
    #   "処理": ["距離が上限を超える観測で同型の anchor P3 を渡す", "OUT と一致なしになることを見る"],
    #   "補足": ["classify の補足どおり、anchor に届いていても信頼度が低ければ OUT にする"]
    # }
    def test_deviation_rejoining_anchor_with_low_is_out(self) -> None:
        decision = bt.classify(
            self._territory(),
            self._obs("Q5", ("z",), distance=9, visits=50, equivalent=frozenset({"P3"})),
            bt.FamiliarityPolicy(),
        )
        self.assertIs(decision.state, bt.TerritoryState.OUT_OF_TERRITORY)
        self.assertIs(decision.match_kind, bt.MatchKind.NONE)

    # {
    #   "責務": {"test_unknown_position_without_visits_is_out": "未知の anchor で学習データの visit が無い局面は OUT になることを確かめる（未知 anchor の fixture）"},
    #   "処理": ["anchor に無い局面 U1 を、正規経路に無い経路と visit 0 で渡す", "信頼度 0 で LOW になり OUT になることを見る"]
    # }
    def test_unknown_position_without_visits_is_out(self) -> None:
        decision = bt.classify(
            self._territory(),
            self._obs("U1", ("q", "r"), distance=0, visits=0),
            bt.FamiliarityPolicy(),
        )
        self.assertIs(decision.state, bt.TerritoryState.OUT_OF_TERRITORY)
        self.assertIs(decision.familiarity_level, bt.FamiliarityLevel.LOW)
        self.assertIs(decision.match_kind, bt.MatchKind.NONE)


if __name__ == "__main__":
    unittest.main()
