"""Shougi man Human Policy v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import json
import math
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "human_policy"))

import human_policy as hp  # noqa: E402

# 検査用の境界は仮の値。実際の Lv 境界は #361 の「Lv1〜Lv4 境界決定」で決めるまで固定しない。
TEST_CUTS = {"test_system": [1000.0, 1500.0, 2000.0]}


# {
#   "責務": {"HumanPolicyTest": "Human Policy v1 の抽出・Lv 分割・漏洩検出・評価指標を確かめる"},
#   "処理": ["対局記録を作る", "各関数の期待値を手計算と比べる", "不正入力を確認する"],
#   "補足": ["境界値は検査用の仮の値（TEST_CUTS、#361 の境界決定まで）"]
# }
class HumanPolicyTest(unittest.TestCase):
    # {
    #   "責務": {"_game": "検査用の対局記録を1件作る"},
    #   "処理": ["既定の人間対人間の対局を作る", "指定された上書きを適用する"],
    #   "引数": {"over": "上書きする項目の dict"},
    #   "戻り値": "対局記録の dict"
    # }
    @staticmethod
    def _game(**over) -> dict:
        game = {
            "source": "test_source",
            "game_id_hash": "g1",
            "strength_system": "test_system",
            "player_strength_sente": 1200.0,
            "player_strength_gote": 1300.0,
            "account_kind": {"sente": "human", "gote": "human"},
            "human_verified": True,
            "moves": ["7g7f", "3c3d"],
            "result": "sente_win",
            "player_key_sente": "p_a",
            "player_key_gote": "p_b",
        }
        game.update(over)
        return game

    # {
    #   "責務": {"test_validate_rejects_bad_input": "必須項目の欠落と不正な result を ValueError にすることを確かめる"},
    #   "処理": ["source を欠いた対局を検査する", "result を不正値にした対局を検査する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_validate_rejects_bad_input(self) -> None:
        game = self._game()
        del game["source"]
        with self.assertRaises(ValueError):
            hp.validate_game(game)
        with self.assertRaises(ValueError):
            hp.validate_game(self._game(result="unknown"))

    # {
    #   "責務": {"test_filter_drops_ai_and_unverified": "bot を含む対局と未検証の対局が除外されることを確かめる"},
    #   "処理": ["人間対人間・bot 混在・未検証の3件を抽出する", "採用1件と除外理由の件数を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_filter_drops_ai_and_unverified(self) -> None:
        games = [
            self._game(game_id_hash="ok"),
            self._game(game_id_hash="bot", account_kind={"sente": "human", "gote": "bot"}),
            self._game(game_id_hash="unverified", human_verified=False),
        ]
        kept, excluded = hp.filter_human_vs_human(games)
        self.assertEqual([g["game_id_hash"] for g in kept], ["ok"])
        self.assertEqual(excluded["not_human_vs_human"], 2)

    # {
    #   "責務": {"test_assign_level_uses_given_cuts": "境界値の上下で Lv が変わり、棋力なしは None になることを確かめる"},
    #   "処理": ["境界の直下・境界ちょうど・境界より上・None を確かめる", "非昇順の cuts を ValueError にする"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_assign_level_uses_given_cuts(self) -> None:
        cuts = TEST_CUTS["test_system"]
        self.assertEqual(hp.assign_level(999.9, cuts), 1)
        self.assertEqual(hp.assign_level(1000.0, cuts), 2)
        self.assertEqual(hp.assign_level(2500.0, cuts), 4)
        self.assertIsNone(hp.assign_level(None, cuts))
        with self.assertRaises(ValueError):
            hp.assign_level(1000.0, [1500.0, 1000.0])

    # {
    #   "責務": {"test_split_requires_same_level": "両対局者が同じ Lv の対局だけが採用され、混在は除外されることを確かめる"},
    #   "処理": ["同じ Lv の対局・Lv が跨る対局・棋力なしの対局を作る", "Lv 別の件数と除外件数を確かめる", "学習 dataset 行に対局者の識別子が無いことを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_split_requires_same_level(self) -> None:
        games = [
            self._game(game_id_hash="same", player_strength_sente=1100.0, player_strength_gote=1200.0),
            self._game(game_id_hash="mixed", player_strength_sente=1100.0, player_strength_gote=1600.0),
            self._game(game_id_hash="none", player_strength_sente=None, player_strength_gote=1200.0),
        ]
        by_level, excluded = hp.split_by_level(games, TEST_CUTS)
        self.assertEqual({lv: [g["game_id_hash"] for g in gs] for lv, gs in by_level.items()}, {2: ["same"]})
        self.assertEqual(excluded["mixed_level"], 1)
        self.assertEqual(excluded["no_rating"], 1)
        record = hp.to_dataset_record(by_level[2][0])
        self.assertNotIn("player_key_sente", record)
        self.assertNotIn("player_key_gote", record)

    # {
    #   "責務": {"test_split_rejects_unknown_system": "境界が未定義の系統を ValueError にすることを確かめる"},
    #   "処理": ["未定義の系統の対局を分割する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_split_rejects_unknown_system(self) -> None:
        with self.assertRaises(ValueError):
            hp.split_by_level([self._game(strength_system="other")], TEST_CUTS)

    # {
    #   "責務": {"test_player_overlap_detects_leak": "学習と held-out で同じ対局者があれば検出することを確かめる"},
    #   "処理": ["対局者 p_b が両側に現れる組を作る", "重複が p_b だけになることを確かめる", "重複が無い組は空集合になることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_player_overlap_detects_leak(self) -> None:
        train = [self._game(player_key_sente="p_a", player_key_gote="p_b")]
        heldout = [self._game(player_key_sente="p_b", player_key_gote="p_c")]
        self.assertEqual(hp.player_overlap(train, heldout), {"p_b"})
        self.assertEqual(hp.player_overlap(train, [self._game(player_key_sente="x", player_key_gote="y")]), set())

    # {
    #   "責務": {"test_policy_metrics_known_values": "既知の分布で Top-k と交差エントロピーの期待値を確かめる"},
    #   "処理": ["標本1は実着手が1位、標本2と3は実着手が3位（標本3は確率0）", "Top-1・Top-2・平均 -log(p) を手計算と比べる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_policy_metrics_known_values(self) -> None:
        samples = [
            {"probs": {"a": 0.5, "b": 0.3, "c": 0.2}, "actual": "a"},
            {"probs": {"a": 0.5, "b": 0.3, "c": 0.2}, "actual": "c"},
            {"probs": {"a": 0.6, "b": 0.4, "c": 0.0}, "actual": "c"},
        ]
        m = hp.policy_metrics(samples, ks=(1, 2))
        self.assertEqual(m["n"], 3)
        self.assertAlmostEqual(m["top_k"][1], 1 / 3)
        self.assertAlmostEqual(m["top_k"][2], 1 / 3)
        self.assertEqual(m["cross_entropy"], math.inf)
        self.assertAlmostEqual(
            hp.policy_metrics(samples[:2], ks=(1,))["cross_entropy"],
            (-math.log(0.5) - math.log(0.2)) / 2,
        )

    # {
    #   "責務": {"test_policy_metrics_rejects_missing_actual": "実着手が候補手に無い時と空入力の既定値を確かめる"},
    #   "処理": ["候補に無い実着手で ValueError になることを確かめる", "空入力で None が入ることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_policy_metrics_rejects_missing_actual(self) -> None:
        with self.assertRaises(ValueError):
            hp.policy_metrics([{"probs": {"a": 1.0}, "actual": "z"}])
        empty = hp.policy_metrics([], ks=(1,))
        self.assertEqual(empty, {"n": 0, "top_k": {1: None}, "cross_entropy": None})

    # {
    #   "責務": {"test_validate_cuts_rejects_bad_input": "系統別境界の型・値・順序の不正を ValueError にすることを確かめる"},
    #   "処理": ["空の dict・非 dict・空の系統名・文字列の境界・bool・NaN・非昇順の各入力を検査する", "正しい境界は通ることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_validate_cuts_rejects_bad_input(self) -> None:
        hp.validate_cuts_by_system(TEST_CUTS)
        hp.validate_cuts_by_system({"s": []})
        bad_inputs = [
            {},
            [1000.0],
            {"": [1000.0]},
            {"s": "1000"},
            {"s": [True]},
            {"s": [float("nan")]},
            {"s": [1500.0, 1000.0]},
        ]
        for bad in bad_inputs:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                hp.validate_cuts_by_system(bad)

    # {
    #   "責務": {"test_summary_counts_levels_and_zero_fill": "Lv 別件数が0件の帯も含み、系統別の内訳と除外件数が正しいことを確かめる"},
    #   "処理": ["Lv1・Lv2・Lv4 の対局と Lv が跨る対局を作る", "levels に Lv3 の 0 件が入ることを確かめる", "by_system_level と総数を確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_summary_counts_levels_and_zero_fill(self) -> None:
        games = [
            self._game(game_id_hash="a", player_strength_sente=900.0, player_strength_gote=950.0),
            self._game(game_id_hash="b", player_strength_sente=1100.0, player_strength_gote=1100.0),
            self._game(game_id_hash="c", player_strength_sente=2600.0, player_strength_gote=2700.0),
            self._game(game_id_hash="d", player_strength_sente=900.0, player_strength_gote=1600.0),
        ]
        result = hp.build_level_datasets(games, TEST_CUTS)
        summary = result["summary"]
        self.assertEqual(summary["levels"], {1: 1, 2: 1, 3: 0, 4: 1})
        self.assertEqual(summary["total"], 3)
        self.assertEqual(summary["excluded"], {"not_human_vs_human": 0, "mixed_level": 1, "no_rating": 0})
        self.assertEqual(summary["by_system_level"], {"test_system": {1: 1, 2: 1, 3: 0, 4: 1}})
        self.assertEqual(summary["cuts_by_system"], TEST_CUTS)
        self.assertEqual(sorted(result["jsonl"]), [1, 2, 3, 4])
        self.assertEqual(result["jsonl"][3], "")

    # {
    #   "責務": {"test_jsonl_format_is_stable": "JSONL 行がキー順で固定され、対局者識別子を含まず、元の値に戻せることを確かめる"},
    #   "処理": ["Lv2 の対局を1件 JSONL にする", "1行で改行を含まないことを確かめる", "player_key が無いことと、JSON に戻した値が dataset 項目と一致することを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_jsonl_format_is_stable(self) -> None:
        game = self._game(moves=["7g7f", "3c3d"])
        text = hp.build_level_datasets([game], TEST_CUTS)["jsonl"][2]
        lines = text.split("\n")
        self.assertEqual(lines[1], "")
        self.assertEqual(len(lines), 2)
        self.assertNotIn("player_key", lines[0])
        record = json.loads(lines[0])
        self.assertEqual(record, hp.to_dataset_record(game))
        self.assertEqual(lines[0], hp.to_jsonl_line(record))
        self.assertEqual(list(record.keys()), sorted(hp.DATASET_KEYS))

    # {
    #   "責務": {"test_build_rejects_bad_input": "不正な境界・Lv・moves の要素を ValueError にすることを確かめる"},
    #   "処理": ["非昇順の境界で build_level_datasets を呼ぶ", "moves に数値が入った対局を検査する", "Lv が境界の数を超える by_level を要約する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_build_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            hp.build_level_datasets([self._game()], {"test_system": [1500.0, 1000.0]})
        with self.assertRaises(ValueError):
            hp.validate_game(self._game(moves=["7g7f", 1]))
        with self.assertRaises(ValueError):
            hp.summarize_level_datasets({5: []}, {}, TEST_CUTS)
        with self.assertRaises(ValueError):
            hp.summarize_level_datasets({0: []}, {}, TEST_CUTS)


if __name__ == "__main__":
    unittest.main()
