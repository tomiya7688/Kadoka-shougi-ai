#!/usr/bin/env python3
"""yuki_pool.py の試験（#517）。`python3 -I tools/yuki_pool/test_yuki_pool.py` で実行する。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

# -I（隔離モード）では実行ファイルの場所が import 経路に入らないため、明示的に加える。
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import yuki_pool

# 合成の設定 hash（実値ではない）。
CONFIG_HASH = "sha256:" + "1" * 64
# sha256(b"abc") の既知の値。
ABC_SHA256 = "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"


# {
#   "責務": {"YukiPoolTest": "yuki_pool の hash 計算・記録の作成・CLI の振る舞いを確かめる"},
#   "処理": ["合成の重みファイルを一時ディレクトリに作って検査する"]
# }
class YukiPoolTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリと合成の重みファイルを用意する"},
    #   "処理": ["TemporaryDirectory を作る", "abc の内容の重みファイルを書く"]
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.weight = Path(self._tmp.name) / "weight.bin"
        self.weight.write_bytes(b"abc")

    # {
    #   "責務": {"test_sha256_matches_known_vector": "重みファイルの sha256 が既知の値と一致することを確かめる"},
    #   "処理": ["abc の内容のファイルの sha256 を求める", "既知の値と比べる"]
    # }
    def test_sha256_matches_known_vector(self) -> None:
        self.assertEqual(yuki_pool.sha256_of_file(self.weight), ABC_SHA256)

    # {
    #   "責務": {"test_hash_format_is_checked": "sha256 形式の検査が接頭辞・桁数・小文字 hex を見ることを確かめる"},
    #   "処理": ["正しい形式を受理する", "大文字・桁不足・接頭辞違いを拒否する"]
    # }
    def test_hash_format_is_checked(self) -> None:
        self.assertTrue(yuki_pool.is_valid_hash(CONFIG_HASH))
        self.assertFalse(yuki_pool.is_valid_hash("sha256:" + "A" * 64))
        self.assertFalse(yuki_pool.is_valid_hash("sha256:" + "1" * 63))
        self.assertFalse(yuki_pool.is_valid_hash("md5:" + "1" * 64))
        self.assertFalse(yuki_pool.is_valid_hash(CONFIG_HASH + "\n"))

    # {
    #   "責務": {"test_model_version_replaces_colon": "model_version が sha256- 接頭辞の token になることを確かめる"},
    #   "処理": ["ABC の sha256 から model_version を作り、期待する文字列と比べる"]
    # }
    def test_model_version_replaces_colon(self) -> None:
        self.assertEqual(
            yuki_pool.model_version_of(ABC_SHA256),
            "sha256-ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        )

    # {
    #   "責務": {"test_build_pool_record_has_four_fields": "登録記録が 4 フィールドと model_version を持つことを確かめる"},
    #   "処理": ["合成の設定 hash で記録を作る", "フィールドの値を比べる"]
    # }
    def test_build_pool_record_has_four_fields(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        self.assertEqual(record["weight_sha256"], ABC_SHA256)
        self.assertEqual(record["search_config_hash"], CONFIG_HASH)
        self.assertEqual(record["orchestrator_config_hash"], CONFIG_HASH)
        self.assertEqual(record["time_control_config_hash"], CONFIG_HASH)
        self.assertEqual(
            record["model_version"], yuki_pool.model_version_of(ABC_SHA256)
        )
        self.assertEqual(len(record), 5)

    # {
    #   "責務": {"test_invalid_config_hash_is_rejected": "不正な設定 hash の記録作成が ValueError になることを確かめる"},
    #   "処理": ["不正な orchestrator の hash で記録を作り、ValueError を確かめる"]
    # }
    def test_invalid_config_hash_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            yuki_pool.build_pool_record(
                self.weight, CONFIG_HASH, "sha256:xyz", CONFIG_HASH
            )

    # {
    #   "責務": {"test_cli_writes_json_record": "CLI が登録記録の JSON を標準出力へ書き、成功で 0 を返すことを確かめる"},
    #   "処理": ["CLI を実行し標準出力を取り出す", "JSON を読んで weight_sha256 を比べる"]
    # }
    def test_cli_writes_json_record(self) -> None:
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = yuki_pool.main(
                [
                    str(self.weight),
                    "--search-config-hash",
                    CONFIG_HASH,
                    "--orchestrator-config-hash",
                    CONFIG_HASH,
                    "--time-control-config-hash",
                    CONFIG_HASH,
                ]
            )
        self.assertEqual(code, yuki_pool.EXIT_OK)
        self.assertEqual(json.loads(output.getvalue())["weight_sha256"], ABC_SHA256)

    # {
    #   "責務": {"test_cli_rejects_missing_weight": "存在しない重みファイルで CLI が失敗終了することを確かめる"},
    #   "処理": ["存在しないパスで CLI を実行し、終了コードが 1 であることを確かめる"]
    # }
    def test_cli_rejects_missing_weight(self) -> None:
        missing = Path(self._tmp.name) / "missing.bin"
        with contextlib.redirect_stderr(io.StringIO()):
            code = yuki_pool.main(
                [
                    str(missing),
                    "--search-config-hash",
                    CONFIG_HASH,
                    "--orchestrator-config-hash",
                    CONFIG_HASH,
                    "--time-control-config-hash",
                    CONFIG_HASH,
                ]
            )
        self.assertEqual(code, yuki_pool.EXIT_INVALID)


if __name__ == "__main__":
    unittest.main()
