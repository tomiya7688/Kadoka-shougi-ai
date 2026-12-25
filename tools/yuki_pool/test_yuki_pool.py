"""yuki_pool.py の試験（#517）。合成の重みと設定 hash だけを使う（仮の値（#517））。"""

from __future__ import annotations

import hashlib
import io
import json
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

import yuki_pool

# 仮の値（#517）: 合成の設定 hash。実際の config hash ではない。
SYNTHETIC_HASH = "sha256:" + "c" * 64


class YukiPoolTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        # 仮の値（#517）: 合成の重みファイル内容。
        self.weight = self.dir / "weight.bin"
        self.weight.write_bytes(b"synthetic weight bytes")
        self.expected_sha = "sha256:" + hashlib.sha256(b"synthetic weight bytes").hexdigest()

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def config(self) -> dict[str, str]:
        return {name: SYNTHETIC_HASH for name in yuki_pool.CONFIG_FIELDS}

    def test_sha256_matches_known_digest(self) -> None:
        self.assertEqual(yuki_pool.sha256_of_file(self.weight), self.expected_sha)

    def test_hash_format_rules(self) -> None:
        self.assertTrue(yuki_pool.is_valid_hash(SYNTHETIC_HASH))
        self.assertFalse(yuki_pool.is_valid_hash("sha256:" + "C" * 64))
        self.assertFalse(yuki_pool.is_valid_hash(("c" * 64)))
        self.assertFalse(yuki_pool.is_valid_hash(None))

    def test_model_version_replaces_prefix(self) -> None:
        self.assertEqual(yuki_pool.model_version_of(self.expected_sha), "sha256-" + self.expected_sha[7:])

    def test_build_record_has_all_fields(self) -> None:
        record = yuki_pool.build_pool_record(self.weight, self.config())
        self.assertEqual(record["weight_sha256"], self.expected_sha)
        self.assertEqual(record["model_version"], yuki_pool.model_version_of(self.expected_sha))
        for name in yuki_pool.CONFIG_FIELDS:
            self.assertEqual(record[name], SYNTHETIC_HASH)

    def test_build_rejects_invalid_or_missing_config(self) -> None:
        bad = self.config()
        bad["search_config_hash"] = "not-a-hash"
        with self.assertRaises(ValueError):
            yuki_pool.build_pool_record(self.weight, bad)
        missing = self.config()
        del missing["time_control_config_hash"]
        with self.assertRaises(ValueError):
            yuki_pool.build_pool_record(self.weight, missing)

    def test_verify_accepts_matching_record(self) -> None:
        record = yuki_pool.build_pool_record(self.weight, self.config())
        self.assertEqual(yuki_pool.verify_pool_record(record, self.weight), [])

    def test_verify_detects_changed_weight(self) -> None:
        record = yuki_pool.build_pool_record(self.weight, self.config())
        self.weight.write_bytes(b"changed weight bytes")
        problems = yuki_pool.verify_pool_record(record, self.weight)
        self.assertTrue(any("一致しません" in problem for problem in problems))

    def test_verify_detects_model_version_mismatch(self) -> None:
        record = yuki_pool.build_pool_record(self.weight, self.config())
        record["model_version"] = "sha256-" + "0" * 64
        problems = yuki_pool.verify_pool_record(record, self.weight)
        self.assertTrue(any("model_version" in problem for problem in problems))

    def test_verify_reports_missing_and_malformed_fields(self) -> None:
        record = yuki_pool.build_pool_record(self.weight, self.config())
        del record["model_version"]
        self.assertIn("model_version がありません", yuki_pool.verify_pool_record(record, self.weight))
        record = yuki_pool.build_pool_record(self.weight, self.config())
        record["orchestrator_config_hash"] = "bad"
        self.assertTrue(yuki_pool.verify_pool_record(record, self.weight))

    def test_cli_build_and_verify_exit_codes(self) -> None:
        args = ["--search-config-hash", SYNTHETIC_HASH, "--orchestrator-config-hash", SYNTHETIC_HASH,
                "--time-control-config-hash", SYNTHETIC_HASH]
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(yuki_pool.main([str(self.weight), *args]), yuki_pool.EXIT_OK)
        record_path = self.dir / "record.json"
        record_path.write_text(out.getvalue(), encoding="utf-8")
        self.assertEqual(json.loads(out.getvalue())["weight_sha256"], self.expected_sha)
        self.assertEqual(yuki_pool.main([str(self.weight), "--verify", str(record_path)]), yuki_pool.EXIT_OK)
        self.weight.write_bytes(b"changed")
        with redirect_stderr(io.StringIO()):
            self.assertEqual(yuki_pool.main([str(self.weight), "--verify", str(record_path)]), yuki_pool.EXIT_INVALID)

    def test_cli_rejects_missing_config_and_broken_json(self) -> None:
        with redirect_stderr(io.StringIO()):
            self.assertEqual(yuki_pool.main([str(self.weight)]), yuki_pool.EXIT_INVALID)
            broken = self.dir / "broken.json"
            broken.write_text("{ not json", encoding="utf-8")
            self.assertEqual(yuki_pool.main([str(self.weight), "--verify", str(broken)]), yuki_pool.EXIT_INVALID)


if __name__ == "__main__":
    unittest.main()
