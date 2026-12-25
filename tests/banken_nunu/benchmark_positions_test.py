"""番犬ヌーヌーの benchmark の局面集合（#516）の検査（標準ライブラリの unittest のみ。対局は行わない）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import benchmark_positions as bpos  # noqa: E402
from benchmark_positions import PositionEntry  # noqa: E402


def _pool(zone: str, count: int, prefix: str = "p") -> list[PositionEntry]:
    return [PositionEntry(position_id=f"{prefix}{zone}{i:03d}", zone=zone, arm="anchor", moves=("7g7f",)) for i in range(count)]


def _all_zones(count: int) -> list[PositionEntry]:
    out: list[PositionEntry] = []
    for zone in ("CORE", "FRINGE", "OUTSIDE"):
        out.extend(_pool(zone, count))
    return out


class EntryValidationTest(unittest.TestCase):
    def test_valid_entry_is_accepted(self) -> None:
        entry = PositionEntry("a1", "CORE", "full", ())
        self.assertEqual(entry.zone, "CORE")

    def test_invalid_values_are_rejected(self) -> None:
        bad_cases = [
            dict(position_id="", zone="CORE", arm="full", moves=()),
            dict(position_id="a", zone="ROUTE", arm="full", moves=()),
            dict(position_id="a", zone="CORE", arm="half", moves=()),
            dict(position_id="a", zone="CORE", arm="full", moves=("",)),
        ]
        for case in bad_cases:
            with self.subTest(case=case), self.assertRaises(ValueError):
                PositionEntry(**case)

    def test_entry_from_mapping_requires_all_keys(self) -> None:
        with self.assertRaises(ValueError):
            bpos.entry_from_mapping({"position_id": "a", "zone": "CORE", "arm": "full"})

    def test_entry_from_mapping_rejects_non_list_moves(self) -> None:
        with self.assertRaises(ValueError):
            bpos.entry_from_mapping({"position_id": "a", "zone": "CORE", "arm": "full", "moves": "7g7f"})

    def test_entry_from_mapping_builds_tuple_moves(self) -> None:
        entry = bpos.entry_from_mapping({"position_id": "a", "zone": "FRINGE", "arm": "anchor", "moves": ["7g7f", "3c3d"]})
        self.assertEqual(entry.moves, ("7g7f", "3c3d"))

    def test_entry_from_state_maps_territory_states(self) -> None:
        self.assertEqual(bpos.entry_from_state("a", "IN_TERRITORY", "full", []).zone, "CORE")
        self.assertEqual(bpos.entry_from_state("b", "NEAR_TERRITORY", "anchor", []).zone, "FRINGE")
        self.assertEqual(bpos.entry_from_state("c", "OUT_OF_TERRITORY", "full", []).zone, "OUTSIDE")

    def test_route_state_is_not_a_position(self) -> None:
        # ROUTE は領域に無いため、開始局面の集合に入れない（仕様不足: #516）
        with self.assertRaises(ValueError):
            bpos.entry_from_state("r", "ROUTE", "anchor", [])


class SelectPositionSetTest(unittest.TestCase):
    def test_selects_same_count_per_zone_in_zone_order(self) -> None:
        chosen = bpos.select_position_set(_all_zones(10), per_zone=4, seed=1)
        self.assertEqual(len(chosen), 12)
        zones = [e.zone for e in chosen]
        self.assertEqual(zones, ["CORE"] * 4 + ["FRINGE"] * 4 + ["OUTSIDE"] * 4)
        for zone in ("CORE", "FRINGE", "OUTSIDE"):
            ids = [e.position_id for e in chosen if e.zone == zone]
            self.assertEqual(ids, sorted(ids))

    def test_same_seed_gives_same_set_and_digest(self) -> None:
        first = bpos.select_position_set(_all_zones(10), per_zone=4, seed=7)
        second = bpos.select_position_set(list(reversed(_all_zones(10))), per_zone=4, seed=7)
        self.assertEqual(first, second)
        self.assertEqual(bpos.position_set_digest(first), bpos.position_set_digest(second))

    def test_different_seed_can_change_the_set(self) -> None:
        a = bpos.select_position_set(_all_zones(10), per_zone=4, seed=1)
        b = bpos.select_position_set(_all_zones(10), per_zone=4, seed=2)
        self.assertNotEqual(bpos.position_set_digest(a), bpos.position_set_digest(b))

    def test_short_zone_is_an_error_not_filled(self) -> None:
        candidates = _pool("CORE", 4) + _pool("FRINGE", 4) + _pool("OUTSIDE", 2)
        with self.assertRaises(ValueError):
            bpos.select_position_set(candidates, per_zone=4, seed=1)

    def test_duplicate_ids_are_rejected(self) -> None:
        dup = _pool("CORE", 4) + [PositionEntry("pCORE000", "FRINGE", "full", ())]
        with self.assertRaises(ValueError):
            bpos.select_position_set(dup, per_zone=1, seed=1)

    def test_per_zone_must_be_positive(self) -> None:
        with self.assertRaises(ValueError):
            bpos.select_position_set(_all_zones(3), per_zone=0, seed=1)

    def test_default_values_are_used_when_not_given(self) -> None:
        chosen = bpos.select_position_set(_all_zones(bpos.DEFAULT_PER_ZONE))
        self.assertEqual(len(chosen), 3 * bpos.DEFAULT_PER_ZONE)


class DigestTest(unittest.TestCase):
    def test_digest_is_sha256_hex_and_depends_on_moves(self) -> None:
        a = [PositionEntry("x", "CORE", "full", ("7g7f",))]
        b = [PositionEntry("x", "CORE", "full", ("2g2f",))]
        digest = bpos.position_set_digest(a)
        self.assertEqual(len(digest), 64)
        self.assertNotEqual(digest, bpos.position_set_digest(b))


if __name__ == "__main__":
    unittest.main()
