"""番犬ヌーヌーの Territory Dataset Recipe と信頼度の差し替えの検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import provenance as pv  # noqa: E402
import territory_recipe as tr  # noqa: E402

TERRITORY = bt.OpeningTerritory("t1", "game", "rules", (("a", "b"),), ("anchor",), (("a", "v"),), 8)


# 検査用の学習記録を作る。
# {
#   "責務": {"_record": "指定の着手列・逸脱位置・勝敗を持つ記録を作る"},
#   "引数": {"record_id": "識別子", "moves": "着手列", "ply": "逸脱位置", "won": "専門側の勝ち", "tags": "上書きする出所タグ"},
#   "戻り値": {"record": "TerritoryRecord"}
# }
def _record(record_id: str, moves: tuple[str, ...], ply: int = -1, won: bool = False, **tags) -> tr.TerritoryRecord:
    data = {
        "territory_id": "t1",
        "anchor_id": "anchor",
        "route_id": "r1",
        "generation": 1,
        "opponent": "",
        "source": "self",
        "deviation_ply": ply,
        "territory_state_at_start": "ROUTE",
        "familiarity": "HIGH",
        "seed": 0,
        "config_hash": "0" * 64,
    }
    data.update(tags)
    return tr.TerritoryRecord(record_id, moves, pv.parse_provenance(data), won)


# 固定の信頼度を返す差し替え用の scorer。
# {
#   "責務": {"FixedScorer": "固定値を返す FamiliarityScorer の検査用の実装"},
#   "フィールド": {"value": "返す信頼度"}
# }
class FixedScorer:
    def __init__(self, value: float) -> None:
        self.value = value

    # {
    #   "責務": {"score": "固定値を返す"},
    #   "引数": {"obs": "観測", "policy": "しきい値"},
    #   "戻り値": {"score": "固定値"}
    # }
    def score(self, obs, policy) -> float:
        return self.value


# Recipe の bucket 分けと採用条件、scorer の差し替えの検査。
# {
#   "責務": {"RecipeTest": "deviation mining の bucket、除外条件、重複、scorer の交換を確かめる"}
# }
class RecipeTest(unittest.TestCase):
    # {
    #   "責務": {"test_buckets": "定跡上と逸脱 3 種が別の source になることを確かめる"}
    # }
    def test_buckets(self) -> None:
        records = [
            _record("1", ("a", "b")),
            _record("2", ("a", "v"), ply=1),
            _record("3", ("a", "x"), ply=1, won=True),
            _record("4", ("a", "y"), ply=1),
        ]
        result = tr.resolve_recipe(tr.TerritoryRecipe(TERRITORY, 1), records)
        self.assertEqual([s["record_ids"] for s in result["sources"]], [["1"], ["2"], ["3"], ["4"]])
        self.assertEqual(result["missing"], [])
        self.assertEqual(result, tr.resolve_recipe(tr.TerritoryRecipe(TERRITORY, 1), records[::-1]))

    # {
    #   "責務": {"test_exclusions": "別の縄張り・後の世代・未承認の外部・同一棋譜を除き、空の bucket を記録する"}
    # }
    def test_exclusions(self) -> None:
        records = [
            _record("1", ("a", "b")),
            _record("2", ("a", "b")),
            _record("3", ("a", "c"), territory_id="other"),
            _record("4", ("a", "d"), generation=2),
            _record("5", ("a", "e"), source="external"),
        ]
        result = tr.resolve_recipe(tr.TerritoryRecipe(TERRITORY, 1), records)
        self.assertEqual([s["record_ids"] for s in result["sources"]], [["1"]])
        self.assertEqual(result["missing"], ["canonical", "counter", "weird"])
        approved = tr.resolve_recipe(tr.TerritoryRecipe(TERRITORY, 1, external_approved=True), records)
        self.assertEqual(approved["sources"][0]["record_ids"], ["1", "5"])

    # {
    #   "責務": {"test_invalid": "逸脱の重み 0、ID の重複、範囲外の逸脱位置を拒否する"}
    # }
    def test_invalid(self) -> None:
        weights = {name: 1.0 for name in tr.BUCKETS}
        weights["counter"] = 0.0
        with self.assertRaises(ValueError):
            tr.TerritoryRecipe(TERRITORY, 1, weights)
        with self.assertRaises(ValueError):
            tr.resolve_recipe(tr.TerritoryRecipe(TERRITORY, 1), [_record("1", ("a",)), _record("1", ("b",))])
        with self.assertRaises(ValueError):
            _record("1", ("a",), ply=1)

    # {
    #   "責務": {"test_swap_scorer": "scorer の交換で逸脱後の状態が変わり、異常値は失敗することを確かめる"}
    # }
    def test_swap_scorer(self) -> None:
        obs = bt.Observation("p", ("z",), 0, 100)
        self.assertEqual(bt.TerritoryTracker(TERRITORY).observe(obs).state, bt.TerritoryState.NEAR_TERRITORY)
        swapped = bt.TerritoryTracker(TERRITORY, scorer=FixedScorer(0.0))
        self.assertEqual(swapped.observe(obs).state, bt.TerritoryState.OUT_OF_TERRITORY)
        for value in (float("nan"), 1.5):
            with self.assertRaises(ValueError):
                bt.TerritoryTracker(TERRITORY, scorer=FixedScorer(value)).observe(obs)


if __name__ == "__main__":
    unittest.main()
