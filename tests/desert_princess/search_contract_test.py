"""search_contract.py の契約・取消・終局・候補無し・同点・先後反転を検査する unittest。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

# tools/desert_princess を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "desert_princess"))

import search_contract as sc  # noqa: E402
from search_contract import SearchContractError  # noqa: E402


def _input(side: str = "sente") -> sc.SearchInput:
    return sc.SearchInput(budget=sc.SearchBudget(max_nodes=100), seed=7, version="v1", side=side)


class SearchInputContractTest(unittest.TestCase):
    def test_budget_rejects_invalid_max_nodes(self):
        for bad in (0, -1, 1.5, True, "10"):
            with self.assertRaises(SearchContractError, msg=repr(bad)):
                sc.SearchBudget(max_nodes=bad)

    def test_input_rejects_invalid_fields(self):
        budget = sc.SearchBudget(max_nodes=1)
        with self.assertRaises(SearchContractError):
            sc.SearchInput(budget=budget, seed=-1, version="v1", side="sente")
        with self.assertRaises(SearchContractError):
            sc.SearchInput(budget=budget, seed=True, version="v1", side="sente")
        with self.assertRaises(SearchContractError):
            sc.SearchInput(budget=budget, seed=0, version="", side="sente")
        with self.assertRaises(SearchContractError):
            sc.SearchInput(budget=budget, seed=0, version="v1", side="black")
        with self.assertRaises(SearchContractError):
            sc.SearchInput(budget={"max_nodes": 1}, seed=0, version="v1", side="sente")


class SelectMoveTest(unittest.TestCase):
    def test_picks_highest_score(self):
        result = sc.select_move(_input(), [("7g7f", 10), ("2g2f", 30), ("6i7h", 20)], False, False, False)
        self.assertEqual(result.move, "2g2f")
        self.assertEqual(result.stop_reason, sc.STOP_COMPLETED)

    def test_tie_picks_first_in_input_order(self):
        result = sc.select_move(_input(), [("7g7f", 5), ("2g2f", 5)], False, False, False)
        self.assertEqual(result.move, "7g7f")
        result = sc.select_move(_input(), [("2g2f", 5), ("7g7f", 5)], False, False, False)
        self.assertEqual(result.move, "2g2f")

    def test_cancelled_returns_no_move(self):
        result = sc.select_move(_input(), [("7g7f", 10)], False, True, False)
        self.assertIsNone(result.move)
        self.assertEqual(result.stop_reason, sc.STOP_CANCELLED)

    def test_cancelled_takes_precedence_over_terminal_and_empty(self):
        result = sc.select_move(_input(), [], True, True, True)
        self.assertEqual(result.stop_reason, sc.STOP_CANCELLED)

    def test_terminal_returns_no_move(self):
        result = sc.select_move(_input(), [("7g7f", 10)], True, False, False)
        self.assertIsNone(result.move)
        self.assertEqual(result.stop_reason, sc.STOP_TERMINAL)

    def test_empty_candidates_returns_no_move(self):
        result = sc.select_move(_input(), [], False, False, False)
        self.assertIsNone(result.move)
        self.assertEqual(result.stop_reason, sc.STOP_NO_CANDIDATES)

    def test_budget_exhausted_with_candidates_keeps_best(self):
        # 予算切れで候補があるときは評価済みの最善を採る。この扱いは仕様不足として設計書に記録する（#304）。
        result = sc.select_move(_input(), [("7g7f", 1), ("2g2f", 9)], False, False, True)
        self.assertEqual(result.move, "2g2f")
        self.assertEqual(result.stop_reason, sc.STOP_BUDGET_EXHAUSTED)

    def test_side_reversal_keeps_same_move(self):
        # 点数は手番側から見た値なので、先手と後手で同じ点数なら同じ手を選ぶ。
        candidates = [("7g7f", 3), ("2g2f", 8), ("6i7h", -4)]
        sente = sc.select_move(_input("sente"), candidates, False, False, False)
        gote = sc.select_move(_input("gote"), candidates, False, False, False)
        self.assertEqual(sente.move, gote.move)
        self.assertEqual(sente.trace["side"], "sente")
        self.assertEqual(gote.trace["side"], "gote")

    def test_same_input_gives_same_trace(self):
        candidates = [("7g7f", 3), ("2g2f", 8)]
        first = sc.select_move(_input(), candidates, False, False, False)
        second = sc.select_move(_input(), candidates, False, False, False)
        self.assertEqual(first, second)
        self.assertEqual(first.trace["candidates"], [{"move": "7g7f", "score": 3}, {"move": "2g2f", "score": 8}])

    def test_rejects_invalid_candidates(self):
        with self.assertRaises(SearchContractError):
            sc.select_move(_input(), [("7g7f", 1), ("7g7f", 2)], False, False, False)
        with self.assertRaises(SearchContractError):
            sc.select_move(_input(), [("", 1)], False, False, False)
        with self.assertRaises(SearchContractError):
            sc.select_move(_input(), [("7g7f", 1.0)], False, False, False)
        with self.assertRaises(SearchContractError):
            sc.select_move(_input(), [("7g7f",)], False, False, False)
        with self.assertRaises(SearchContractError):
            sc.select_move({"side": "sente"}, [], False, False, False)


class SearchResultContractTest(unittest.TestCase):
    def test_rejects_inconsistent_move_and_stop_reason(self):
        with self.assertRaises(SearchContractError):
            sc.SearchResult(None, sc.STOP_COMPLETED)
        with self.assertRaises(SearchContractError):
            sc.SearchResult("7g7f", sc.STOP_CANCELLED)
        with self.assertRaises(SearchContractError):
            sc.SearchResult("7g7f", "unknown")


if __name__ == "__main__":
    unittest.main()
