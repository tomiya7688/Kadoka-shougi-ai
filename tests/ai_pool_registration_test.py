#!/usr/bin/env python3
"""AI Pool 登録情報の変換・検査の試験（#4）。標準ライブラリの unittest だけを使う。"""

from __future__ import annotations

import copy
import json
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "ai_pool"))

import ai_pool_registration as reg  # noqa: E402

# 技術 manifest v1（#209）の models/examples/technique_manifests/flat_monte_carlo.json と同じ内容。
FLAT_MONTE_CARLO = {
    "format": "kadoka.technique_manifest.v1",
    "technique_id": "flat_monte_carlo",
    "version": "1.0.0",
    "applicable_games": ["othello", "shogi", "tetris"],
    "information_type": "stochastic",
    "role": "search",
    "layer": "any",
    "training_required": False,
    "inference_cost": "high",
    "training_cost": "none",
    "hardware": {
        "cpu_supported": True,
        "gpu_supported": True,
        "gpu_required": False,
        "variants": [
            {"name": "cpu_light", "device": "cpu", "size_class": "light"},
            {"name": "gpu_heavy", "device": "gpu", "size_class": "heavy"},
        ],
    },
    "stochasticity": "stochastic",
    "confidence_support": True,
    "checkpoint_support": {"supported": False, "format": None},
    "io_contract": {"input": "game adapter の合法手とプレイアウト", "output": "手ごとの勝率と訪問回数"},
    "strengths": ["評価関数がなくても手を比較できる"],
    "failure_modes": ["試行回数が少ないと結果の分散が大きい"],
    "source": {"project": "Kadoka-shougi-ai", "reference": "tools/pure_flat_monte_carlo"},
    "license": "Apache-2.0",
    "experiment_evidence": [],
    "compatible_adapter_capabilities": ["legal_move_generation", "terminal_detection", "random_playout"],
    "cross_game_review": {"status": "not_reviewed", "reviewed_games": []},
}

# 学習が必要な手法（評価関数を学習する想定）の技術 manifest。
TRAINED_EVALUATOR = copy.deepcopy(FLAT_MONTE_CARLO)
TRAINED_EVALUATOR.update(
    {
        "technique_id": "trained_evaluator",
        "role": "evaluation",
        "information_type": "perfect",
        "training_required": True,
        "training_cost": "high",
        "stochasticity": "deterministic",
        "checkpoint_support": {"supported": True, "format": "kadoka.checkpoint.v1"},
        "cross_game_review": {"status": "reviewed", "reviewed_games": ["shogi"]},
    }
)


class ToRegistrationTest(unittest.TestCase):
    """変換の結果が登録項目へ正しく写されるかを確かめる試験。"""

    def test_flat_monte_carlo_maps_all_fields(self) -> None:
        """変換結果が登録項目の集合と値を持つことを確かめる。"""
        registration = reg.to_registration(FLAT_MONTE_CARLO)
        self.assertEqual(set(registration), reg.REGISTRATION_KEYS)
        self.assertEqual(registration["entry_id"], "flat_monte_carlo@1.0.0")
        self.assertEqual(registration["games"], ["othello", "shogi", "tetris"])
        self.assertFalse(registration["requires_training"])
        self.assertFalse(registration["requires_gpu"])
        self.assertEqual(
            registration["variants"],
            [
                {"name": "cpu_light", "device": "cpu", "size_class": "light"},
                {"name": "gpu_heavy", "device": "gpu", "size_class": "heavy"},
            ],
        )
        self.assertEqual(registration["checkpoint"], {"supported": False, "format": None})
        self.assertEqual(registration["source_reference"], "tools/pure_flat_monte_carlo")
        self.assertEqual(registration["review_status"], "not_reviewed")

    def test_trained_manifest_keeps_checkpoint_and_review(self) -> None:
        """学習が必要な手法の checkpoint と reviewed_games が保たれることを確かめる。"""
        registration = reg.to_registration(TRAINED_EVALUATOR)
        self.assertTrue(registration["requires_training"])
        self.assertEqual(registration["training_cost"], "high")
        self.assertEqual(registration["checkpoint"], {"supported": True, "format": "kadoka.checkpoint.v1"})
        self.assertEqual(registration["review_status"], "reviewed")
        self.assertEqual(registration["reviewed_games"], ["shogi"])

    def test_conversion_is_deterministic(self) -> None:
        """同じ manifest から同じ JSON 文字列ができることを確かめる（再現性）。"""
        first = json.dumps(reg.to_registration(FLAT_MONTE_CARLO), sort_keys=True)
        second = json.dumps(reg.to_registration(copy.deepcopy(FLAT_MONTE_CARLO)), sort_keys=True)
        self.assertEqual(first, second)

    def test_round_trip_through_json(self) -> None:
        """登録情報を JSON に書いて読み戻しても同じ値になり、検査を通ることを確かめる。"""
        registration = reg.to_registration(TRAINED_EVALUATOR)
        restored = json.loads(json.dumps(registration, ensure_ascii=False))
        self.assertEqual(restored, registration)
        self.assertEqual(reg.validate_registration(restored), [])

    def test_missing_manifest_key_is_rejected(self) -> None:
        """変換に必要な項目が欠けた manifest を ValueError で拒否することを確かめる。"""
        broken = copy.deepcopy(FLAT_MONTE_CARLO)
        del broken["license"]
        with self.assertRaises(ValueError) as ctx:
            reg.to_registration(broken)
        self.assertIn("PR003 license", str(ctx.exception))

    def test_wrong_manifest_format_is_rejected(self) -> None:
        """技術 manifest v1 以外の format を拒否することを確かめる。"""
        broken = copy.deepcopy(FLAT_MONTE_CARLO)
        broken["format"] = "kadoka.other.v1"
        self.assertIn("PR002 format", reg.validate_manifest_input(broken)[0])

    def test_non_object_manifest_is_rejected(self) -> None:
        """ルートがオブジェクトでない入力を拒否することを確かめる。"""
        self.assertEqual(reg.validate_manifest_input([]), ["PR001 root: ルートはオブジェクトである必要があります"])


class ValidateRegistrationTest(unittest.TestCase):
    """登録情報の検査（validate_registration）の試験。"""

    def setUp(self) -> None:
        """各試験の前に、有効な登録情報を作り直す。"""
        self.valid = reg.to_registration(FLAT_MONTE_CARLO)

    def test_valid_registration_has_no_errors(self) -> None:
        """有効な登録情報は違反が無いことを確かめる。"""
        self.assertEqual(reg.validate_registration(self.valid), [])

    def test_unknown_and_missing_keys_are_reported(self) -> None:
        """未知の項目と欠落項目をそれぞれ検出することを確かめる。"""
        data = dict(self.valid)
        data["extra"] = 1
        del data["license"]
        errors = reg.validate_registration(data)
        self.assertIn("PR004 extra: 未知の項目です", errors)
        self.assertIn("PR005 license: 必須項目がありません", errors)

    def test_entry_id_mismatch_is_reported(self) -> None:
        """entry_id が technique_id@version と一致しない時に検出することを確かめる。"""
        data = dict(self.valid, entry_id="other@1.0.0")
        self.assertTrue(any(e.startswith("PR008") for e in reg.validate_registration(data)))

    def test_training_cost_must_match_requires_training(self) -> None:
        """学習の要否と training_cost の食い違いを検出することを確かめる。"""
        data = dict(self.valid, requires_training=True)
        self.assertTrue(any(e.startswith("PR016") for e in reg.validate_registration(data)))

    def test_invalid_games_and_variants_are_reported(self) -> None:
        """未知の game 名と、重複する variant 名を検出することを確かめる。"""
        data = dict(self.valid, games=["chess"])
        self.assertTrue(any(e.startswith("PR007") for e in reg.validate_registration(data)))
        data = dict(self.valid, variants=[self.valid["variants"][0], self.valid["variants"][0]])
        self.assertTrue(any(e.startswith("PR018") for e in reg.validate_registration(data)))

    def test_reviewed_requires_reviewed_games_within_games(self) -> None:
        """reviewed の時は reviewed_games が1件以上、かつ games の範囲にあることを確かめる。"""
        data = dict(self.valid, review_status="reviewed", reviewed_games=[])
        self.assertTrue(any(e.startswith("PR021") for e in reg.validate_registration(data)))
        data = dict(self.valid, review_status="reviewed", reviewed_games=["tetris"], games=["shogi"])
        self.assertTrue(any(e.startswith("PR021") for e in reg.validate_registration(data)))


class CliTest(unittest.TestCase):
    """CLI（main）の終了コードと出力を確かめる試験。"""

    def test_cli_converts_manifest_file(self) -> None:
        """有効な manifest ファイルを変換し、終了コード 0 と JSON 配列を出すことを確かめる。"""
        import contextlib
        import io
        import tempfile

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "flat.json"
            path.write_text(json.dumps(FLAT_MONTE_CARLO, ensure_ascii=False), encoding="utf-8")
            out = io.StringIO()
            argv = sys.argv
            sys.argv = ["ai_pool_registration.py", str(path)]
            try:
                with contextlib.redirect_stdout(out):
                    code = reg.main()
            finally:
                sys.argv = argv
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out.getvalue())[0]["entry_id"], "flat_monte_carlo@1.0.0")


if __name__ == "__main__":
    unittest.main()
