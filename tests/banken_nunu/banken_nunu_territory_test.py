"""番犬ヌーヌーの Opening Territory 部品の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402


# {
#   "責務": {"BankenNunuTerritoryTest": "Opening Territory の判定・選択・provenance・生成配分を確かめる"},
#   "処理": ["縄張りの検査を確かめる", "状態の判定を確かめる", "着手の選択を確かめる", "provenance と生成配分を確かめる"],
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
    #   "引数": {"position_id": "局面", "route": "着手の列", "distance": "anchor からの距離", "visits": "visit 回数"},
    #   "戻り値": "Observation"
    # }
    @staticmethod
    def _obs(position_id: str, route: tuple[str, ...], distance: int = 0, visits: int = 10,
             equivalent: frozenset[str] = frozenset()) -> bt.Observation:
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
    #   "処理": ["同型の anchor id を渡す", "IN と TRANSPOSITION になることを見る"]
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
    #   "責務": {"test_tracker_never_returns_to_route": "逸脱の後に、正規経路の局面へ戻っても ROUTE にならないことを確かめる"},
    #   "処理": ["逸脱の観測で OUT にする", "同じ正規経路の接頭辞を持つ観測でも、経路が逸脱していれば ROUTE にならないことを見る", "履歴の長さを確かめる"]
    # }
    def test_tracker_never_returns_to_route(self) -> None:
        tracker = bt.TerritoryTracker(self._territory())
        tracker.observe(self._obs("P1", ("a",)))
        tracker.observe(self._obs("Q1", ("a", "z"), distance=9, visits=50))
        self.assertEqual(len(tracker.history), 2)
        self.assertIsNot(tracker.history[-1].state, bt.TerritoryState.ROUTE)

    # {
    #   "責務": {"test_choose_move_by_state": "状態ごとに使う着手の出所が正しいことを確かめる"},
    #   "処理": ["定跡・専門・fallback の固定の着手源を作る", "ROUTE・IN・OUT の順に出所を見る"]
    # }
    def test_choose_move_by_state(self) -> None:
        territory = self._territory()
        opening = _Fixed("c1")
        specialist = _Fixed("s1")
        fallback = _Fixed("f1")
        legal = ("c1", "s1", "f1")
        route_decision = bt.TerritoryDecision(bt.TerritoryState.ROUTE, bt.MatchKind.EXACT_ROUTE, bt.FamiliarityLevel.HIGH, False, "")
        result = bt.choose_move(route_decision, "P1", ("a",), legal, specialist, fallback, opening)
        self.assertEqual((result.move, result.source, result.fallback_used), ("c1", "opening", False))
        in_decision = bt.TerritoryDecision(bt.TerritoryState.IN_TERRITORY, bt.MatchKind.EXACT_POSITION, bt.FamiliarityLevel.HIGH, False, "")
        result = bt.choose_move(in_decision, "P3", ("a", "b", "c"), legal, specialist, fallback, opening)
        self.assertEqual((result.move, result.source), ("s1", "specialist"))
        out_decision = bt.TerritoryDecision(bt.TerritoryState.OUT_OF_TERRITORY, bt.MatchKind.NONE, bt.FamiliarityLevel.LOW, False, "")
        result = bt.choose_move(out_decision, "Q1", ("z",), legal, specialist, fallback, opening)
        self.assertEqual((result.move, result.source, result.fallback_used), ("f1", "fallback", True))
        # OUT で fallback が無ければ失敗にする（既定の着手で代用しない）
        with self.assertRaises(ValueError):
            bt.choose_move(out_decision, "Q1", ("z",), legal, specialist, None, opening)

    # {
    #   "責務": {"test_choose_move_falls_back_on_invalid_specialist": "専門モデルの着手が合法手に無い時は fallback へ回すことを確かめる"},
    #   "処理": ["合法手外の着手を返す専門モデルを作る", "IN で fallback が使われることを見る"]
    # }
    def test_choose_move_falls_back_on_invalid_specialist(self) -> None:
        decision = bt.TerritoryDecision(bt.TerritoryState.IN_TERRITORY, bt.MatchKind.EXACT_POSITION, bt.FamiliarityLevel.HIGH, False, "")
        result = bt.choose_move(decision, "P3", ("a", "b", "c"), ("f1",), _Fixed("illegal"), _Fixed("f1"), None)
        self.assertEqual((result.move, result.source, result.fallback_used), ("f1", "fallback", True))
        self.assertIsNone(result.specialist_proposal)

    # {
    #   "責務": {"test_choose_move_rejects_empty_legal_moves": "合法手が空の時に失敗することを確かめる"},
    #   "処理": ["合法手を空にして呼ぶ", "ValueError になることを見る"]
    # }
    def test_choose_move_rejects_empty_legal_moves(self) -> None:
        decision = bt.TerritoryDecision(bt.TerritoryState.IN_TERRITORY, bt.MatchKind.EXACT_POSITION, bt.FamiliarityLevel.HIGH, False, "")
        with self.assertRaises(ValueError):
            bt.choose_move(decision, "P3", (), (), _Fixed("x"), None, None)

    # {
    #   "責務": {"test_provenance_requires_keys_and_admission": "provenance の必須キー・形式・外部データの採用可否を確かめる"},
    #   "処理": ["必須キーが欠けた辞書を拒否する", "正しい辞書を読む", "外部データは承認が無ければ採用しないことを見る"]
    # }
    def test_provenance_requires_keys_and_admission(self) -> None:
        data = _provenance_dict()
        with self.assertRaises(ValueError):
            bt.parse_provenance({k: v for k, v in data.items() if k != "seed"})
        with self.assertRaises(ValueError):
            bad = dict(data, config_hash="ABC")
            bt.parse_provenance(bad)
        prov = bt.parse_provenance(data)
        self.assertTrue(bt.is_admissible_for_specialist(prov))
        external = bt.parse_provenance(dict(data, source="external"))
        self.assertFalse(bt.is_admissible_for_specialist(external))
        self.assertTrue(bt.is_admissible_for_specialist(external, external_approved=True))

    # {
    #   "責務": {"test_deviation_bucket": "逸脱の bucket の分類を確かめる"},
    #   "処理": ["許される変化は canonical", "咎められた逸脱は counter", "それ以外は weird"]
    # }
    def test_deviation_bucket(self) -> None:
        self.assertIs(bt.classify_deviation(True, False), bt.DeviationBucket.CANONICAL)
        self.assertIs(bt.classify_deviation(False, True), bt.DeviationBucket.COUNTER)
        self.assertIs(bt.classify_deviation(False, False), bt.DeviationBucket.WEIRD)

    # {
    #   "責務": {"test_generation_split_and_seed": "生成件数の配分と seed の決定性を確かめる"},
    #   "処理": ["10 件を 70% で割ると 7 と 3 になることを見る", "不正な割合を拒否する", "同じ入力で同じ seed、分岐番号が違えば別の seed になることを見る"]
    # }
    def test_generation_split_and_seed(self) -> None:
        self.assertEqual(bt.split_generation_counts(10, 70), (7, 3))
        with self.assertRaises(ValueError):
            bt.split_generation_counts(10, 101)
        seed_a = bt.derive_branch_seed(1, "t1", "P3", 0)
        self.assertEqual(seed_a, bt.derive_branch_seed(1, "t1", "P3", 0))
        self.assertNotEqual(seed_a, bt.derive_branch_seed(1, "t1", "P3", 1))

    # {
    #   "責務": {"test_config_hash_is_stable": "同じ設定は同じ hash になり、値が違えば別の hash になることを確かめる"},
    #   "処理": ["キー順が違う同じ設定の hash を比べる", "値が違う設定の hash を比べる"]
    # }
    def test_config_hash_is_stable(self) -> None:
        self.assertEqual(bt.config_hash({"a": 1, "b": 2}), bt.config_hash({"b": 2, "a": 1}))
        self.assertNotEqual(bt.config_hash({"a": 1}), bt.config_hash({"a": 2}))
        self.assertEqual(len(bt.config_hash({"a": 1})), 64)


# テスト用の固定着手源。
# {
#   "責務": {"_Fixed": "常に同じ着手を返す着手源（テスト用）"},
#   "フィールド": {"move": "返す着手"},
#   "補足": ["テスト専用。実装には使わない"]
# }
class _Fixed:
    # {
    #   "責務": {"__init__": "返す着手を保持する"},
    #   "引数": {"move": "返す着手"}
    # }
    def __init__(self, move: str) -> None:
        self.move = move

    # {
    #   "責務": {"select_move": "保持した着手を返す"},
    #   "引数": {"position_id": "局面（未使用）", "legal_moves": "合法手（未使用）"},
    #   "戻り値": {"move": "保持した着手"}
    # }
    def select_move(self, position_id: str, legal_moves: object) -> str:
        return self.move


# テスト用の provenance 辞書を作る。
# {
#   "責務": {"_provenance_dict": "検査に使う正しい provenance の辞書を作る"},
#   "戻り値": {"data": "必須キーを揃えた辞書"},
#   "補足": ["config_hash は 64 桁の小文字 16 進"]
# }
def _provenance_dict() -> dict[str, object]:
    return {
        "territory_id": "t1",
        "anchor_id": "P3",
        "route_id": "a-b-c",
        "generation": 2,
        "opponent": "opp_x",
        "source": "self",
        "deviation_ply": -1,
        "territory_state_at_start": "ROUTE",
        "familiarity": 0.5,
        "seed": 42,
        "config_hash": "0" * 64,
    }


if __name__ == "__main__":
    unittest.main()
