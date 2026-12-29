#!/usr/bin/env python3
"""公式ユキムラの AI Pool 登録記録（重みの sha256 と各設定 hash）を作って標準出力へ書く CLI（#517）。"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

# sha256 の接頭辞と、小文字 hex 64 桁の形式（C++ 側の is_weight_hash と同じ規則）。
HASH_PREFIX = "sha256:"
HASH_PATTERN = re.compile(r"^sha256:[0-9a-f]{64}$")
# 読み込み単位。重みファイルは大きいため、全体を一度に読まない。
READ_CHUNK_BYTES = 1 << 20
# 終了コード。引数の形式の誤り（必須引数の欠落など）は argparse により 2 で終わる（EXIT_INVALID は使わない）。
EXIT_OK = 0
EXIT_INVALID = 1


# {
#   "責務": {"is_valid_hash": "sha256:<64桁小文字hex> の形式かを判定する"},
#   "処理": ["接頭辞と 64 桁の小文字 hex を正規表現で照合する"],
#   "引数": {"value": "判定する文字列"},
#   "戻り値": {"is_valid": "形式が正しければ True"}
# }
def is_valid_hash(value: str) -> bool:
    return HASH_PATTERN.fullmatch(value) is not None


# {
#   "責務": {"sha256_of_file": "重みファイルの sha256 を、ファイル全体をチャンクで読んで求める"},
#   "処理": ["通常ファイルか確かめ、通常ファイルでなければ ValueError にする", "ファイルを READ_CHUNK_BYTES ずつ開いて読む", "sha256 に順に流し込む", "sha256:<hex> 形式で返す"],
#   "引数": {"path": "重みファイルのパス"},
#   "戻り値": {"weight_sha256": "sha256:<64桁小文字hex>"},
#   "エラー": {"ValueError": "通常ファイルでないとき（ディレクトリ、/dev/null など。存在しないパスも含む）", "OSError": "ファイルを開けない、または読めないとき"}
# }
def sha256_of_file(path: Path) -> str:
    if not path.is_file():
        raise ValueError(f"weight must be a regular file: {path}")
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(READ_CHUNK_BYTES), b""):
            digest.update(chunk)
    return HASH_PREFIX + digest.hexdigest()


# {
#   "責務": {"model_version_of": "重みの sha256 から個体の model_version を決める（':' を token に使えないため '-' に置き換える）"},
#   "処理": ["接頭辞 sha256: を sha256- に置き換える"],
#   "引数": {"weight_sha256": "sha256:<hex> 形式の重み hash"},
#   "戻り値": {"model_version": "sha256-<hex> 形式の文字列"}
# }
def model_version_of(weight_sha256: str) -> str:
    return "sha256-" + weight_sha256[len(HASH_PREFIX) :]


# {
#   "責務": {"build_pool_record": "重みの sha256 と 3 種類の設定 hash から、登録記録（JSON の辞書）を作る"},
#   "処理": ["重みファイルの sha256 を求める", "各設定 hash の形式を検査する", "model_version を決める", "4 つのフィールドを辞書にまとめる"],
#   "引数": {
#     "weight_path": "重みファイルのパス",
#     "search_config_hash": "探索設定の config hash（sha256:<hex>）",
#     "orchestrator_config_hash": "orchestrator 設定の config hash（sha256:<hex>）",
#     "time_control_config_hash": "時間制御設定の config hash（sha256:<hex>）"
#   },
#   "戻り値": {"record": "weight_sha256・各 config hash・model_version を持つ辞書"},
#   "エラー": {"ValueError": "設定 hash の形式が不正なとき、または重みが通常ファイルでないとき", "OSError": "重みファイルを読めないとき"}
# }
def build_pool_record(
    weight_path: Path,
    search_config_hash: str,
    orchestrator_config_hash: str,
    time_control_config_hash: str,
) -> dict[str, str]:
    config_hashes = {
        "search_config_hash": search_config_hash,
        "orchestrator_config_hash": orchestrator_config_hash,
        "time_control_config_hash": time_control_config_hash,
    }
    for name, value in config_hashes.items():
        if not is_valid_hash(value):
            raise ValueError(f"{name} must be sha256:<64桁小文字hex>")
    weight_sha256 = sha256_of_file(weight_path)
    record = {"weight_sha256": weight_sha256}
    record.update(config_hashes)
    record["model_version"] = model_version_of(weight_sha256)
    return record


# {
#   "責務": {"main": "コマンドライン引数から登録記録を作り、JSON として標準出力へ書く"},
#   "処理": ["引数を読む", "build_pool_record で記録を作る", "JSON を標準出力へ書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功時 0、入力の不備や読込失敗時 1、必須引数の欠落など引数の形式の誤りは argparse により 2"},
#   "補足": ["登録先 official/yuki/pool_registry.json への書込みは行わない（ファイル構造は仕様不足のため、#517）"]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの登録記録を作る")
    parser.add_argument("weight", type=Path, help="重みファイルのパス")
    parser.add_argument("--search-config-hash", required=True)
    parser.add_argument("--orchestrator-config-hash", required=True)
    parser.add_argument("--time-control-config-hash", required=True)
    args = parser.parse_args(argv)
    try:
        record = build_pool_record(
            args.weight,
            args.search_config_hash,
            args.orchestrator_config_hash,
            args.time_control_config_hash,
        )
    except (ValueError, OSError) as error:
        print(f"yuki_pool: {error}", file=sys.stderr)
        return EXIT_INVALID
    json.dump(record, sys.stdout, ensure_ascii=True, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
