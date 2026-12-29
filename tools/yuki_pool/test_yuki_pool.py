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

    # {
    #   "責務": {"test_verify_accepts_matching_record": "重みと一致する登録記録が検査に合格し、model_version を再現できることを確かめる（#517）"},
    #   "処理": ["合成の重みで記録を作る", "verify_pool_record の結果が空であることを確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_verify_accepts_matching_record(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        self.assertEqual(yuki_pool.verify_pool_record(record, self.weight), [])

    # {
    #   "責務": {"test_verify_rejects_changed_weight": "重みを変えると登録記録の検査が不一致になることを確かめる（#517）"},
    #   "処理": ["記録を作ってから重みの内容を書き換える", "不一致の説明が 1 件以上あることを確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_verify_rejects_changed_weight(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        self.weight.write_bytes(b"abd")
        problems = yuki_pool.verify_pool_record(record, self.weight)
        self.assertTrue(any("sha256" in problem for problem in problems))

    # {
    #   "責務": {"test_verify_rejects_wrong_model_version": "model_version が weight_sha256 から再現できない記録を拒否することを確かめる（#517）"},
    #   "処理": ["記録の model_version を別の値に変える", "model_version の不一致が報告されることを確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_verify_rejects_wrong_model_version(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        record["model_version"] = "sha256-" + "0" * 64
        problems = yuki_pool.verify_pool_record(record, self.weight)
        self.assertEqual(
            problems, ["model_version が weight_sha256 から再現できません"]
        )

    # {
    #   "責務": {"test_verify_reports_missing_and_invalid_fields": "欠けたフィールドと不正な hash が報告されることを確かめる（#517）"},
    #   "処理": ["欠けた記録を検査して欠落を確かめる", "不正な設定 hash の記録を検査して形式不正を確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_verify_reports_missing_and_invalid_fields(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        broken = dict(record)
        del broken["model_version"]
        self.assertEqual(
            yuki_pool.verify_pool_record(broken, self.weight),
            ["model_version がありません"],
        )
        record["search_config_hash"] = []
        problems = yuki_pool.verify_pool_record(record, self.weight)
        self.assertEqual(problems, ["search_config_hash の形式が不正です"])

    # {
    #   "責務": {"test_cli_verify_exit_codes": "--verify の終了コードが一致で 0、不一致と壊れた JSON で 1 になることを確かめる（#517）"},
    #   "処理": ["一致する記録で 0 を確かめる", "重みを変えて 1 を確かめる", "壊れた JSON で 1 を確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_cli_verify_exit_codes(self) -> None:
        record = yuki_pool.build_pool_record(
            self.weight, CONFIG_HASH, CONFIG_HASH, CONFIG_HASH
        )
        record_path = Path(self._tmp.name) / "record.json"
        record_path.write_text(json.dumps(record), encoding="utf-8")
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(
                yuki_pool.main([str(self.weight), "--verify", str(record_path)]),
                yuki_pool.EXIT_OK,
            )
            self.assertEqual(
                yuki_pool.main(
                    [
                        str(self.weight.parent / "missing.bin"),
                        "--verify",
                        str(record_path),
                    ]
                ),
                yuki_pool.EXIT_INVALID,
            )
            self.weight.write_bytes(b"abd")
            self.assertEqual(
                yuki_pool.main([str(self.weight), "--verify", str(record_path)]),
                yuki_pool.EXIT_INVALID,
            )
            record_path.write_text("{not json", encoding="utf-8")
            self.assertEqual(
                yuki_pool.main([str(self.weight), "--verify", str(record_path)]),
                yuki_pool.EXIT_INVALID,
            )

    # {
    #   "責務": {"test_cli_requires_config_hashes_when_recording": "記録作成で設定 hash を省くと失敗終了することを確かめる（#517）"},
    #   "処理": ["設定 hash を省いて CLI を実行し、終了コードが 1 であることを確かめる"]
    #   "引数": [],
    #   "戻り値": []
    # }
    def test_cli_requires_config_hashes_when_recording(self) -> None:
        with contextlib.redirect_stderr(io.StringIO()):
            code = yuki_pool.main([str(self.weight)])
        self.assertEqual(code, yuki_pool.EXIT_INVALID)


if __name__ == "__main__":
    unittest.main()
