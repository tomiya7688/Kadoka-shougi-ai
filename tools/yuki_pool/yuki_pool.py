#!/usr/bin/env python3
"""公式ユキムラの AI Pool 登録記録（重みの sha256 と各設定 hash）を作って標準出力へ書き、指定時は pool_registry.json へ追記する CLI（#517）。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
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
# pool_registry.json の版。構造を変えたら上げる。
REGISTRY_SCHEMA_VERSION = 1


# {
#   "責務": {"is_valid_hash": "sha256:<64桁小文字hex> の形式かを判定する"},
#   "処理": ["接頭辞と 64 桁の小文字 hex を正規表現で照合する"],
#   "引数": {"value": "判定する文字列"},
#   "戻り値": {"is_valid": "形式が正しければ True"}
# }
def is_valid_hash(value: str) -> bool:
    return HASH_PATTERN.fullmatch(value) is not None


# {
#   "責務": {"sha256_of_file": "重みや manifest のファイルの sha256 を、ファイル全体をチャンクで読んで求める"},
#   "処理": ["通常ファイルか確かめ、通常ファイルでなければ ValueError にする", "ファイルを READ_CHUNK_BYTES ずつ開いて読む", "sha256 に順に流し込む", "sha256:<hex> 形式で返す"],
#   "引数": {"path": "重みファイルのパス"},
#   "戻り値": {"weight_sha256": "sha256:<64桁小文字hex>"},
#   "エラー": {"ValueError": "通常ファイルでないとき（ディレクトリ、/dev/null など。存在しないパスも含む）", "OSError": "ファイルを開けない、または読めないとき"}
# }
def sha256_of_file(path: Path) -> str:
    if not path.is_file():
        raise ValueError(f"input must be a regular file: {path}")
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
#   "責務": {"load_registry": "pool_registry.json を読み、構造を検査する。ファイルが無ければ空の登録簿を返す"},
#   "処理": ["ファイルが無ければ空の登録簿を作る", "JSON を読む", "schema_version と entries の配列、各エントリの model_version を検査する"],
#   "引数": {"path": "pool_registry.json のパス"},
#   "戻り値": {"registry": "schema_version と entries を持つ辞書"},
#   "エラー": {"ValueError": "JSON や構造が不正なとき", "OSError": "ファイルを読めないとき"}
# }
def load_registry(path: Path) -> dict:
    if not path.exists():
        return {"schema_version": REGISTRY_SCHEMA_VERSION, "entries": []}
    registry = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(registry, dict) or registry.get("schema_version") != REGISTRY_SCHEMA_VERSION:
        raise ValueError(f"unsupported pool registry schema: {path}")
    entries = registry.get("entries")
    if not isinstance(entries, list) or not all(
        isinstance(entry, dict) and isinstance(entry.get("model_version"), str) for entry in entries
    ):
        raise ValueError(f"pool registry entries are invalid: {path}")
    return registry


# {
#   "責務": {"check_verdict": "2件目以降の登録が、直前の採用版より強いという同一 compute の判定を持つことを確かめる"},
#   "処理": ["判定ファイルを読む", "adopted が真かを確かめる", "判定の候補と基準の重み hash が、今回の版と直前の版に一致するかを確かめる"],
#   "引数": {"verdict_path": "yuki_same_compute.py の出力。無ければ None", "record": "今回の登録記録", "previous": "直前の登録エントリ"},
#   "戻り値": [],
#   "エラー": {"ValueError": "判定が無い、不採用、または重みが一致しないとき", "OSError": "判定ファイルを読めないとき"}
# }
def check_verdict(verdict_path: Path | None, record: dict, previous: dict) -> None:
    if verdict_path is None:
        raise ValueError("--verdict is required when the pool already has an adopted version")
    verdict = json.loads(verdict_path.read_text(encoding="utf-8"))
    if not isinstance(verdict, dict) or verdict.get("adopted") is not True:
        raise ValueError("verdict does not adopt the candidate")
    if verdict.get("candidate_weight_sha256") != record["weight_sha256"]:
        raise ValueError("verdict candidate weight does not match the registered weight")
    if verdict.get("baseline_weight_sha256") != previous.get("weight_sha256"):
        raise ValueError("verdict baseline weight does not match the latest adopted version")


# {
#   "責務": {"append_to_registry": "登録記録を pool_registry.json へ追記する"},
#   "処理": ["登録簿を読む", "同じ model_version があれば拒否する", "既存の版があれば同一 compute の判定を確かめる", "末尾に追記し、一時ファイルから置き換える"],
#   "引数": {"registry_path": "pool_registry.json のパス", "record": "manifest_sha256 を含む登録記録", "verdict_path": "同一 compute の判定ファイル（初回は None でよい）"},
#   "戻り値": [],
#   "副作用": {"registry_path": "親ディレクトリを作り、ファイルを置き換える"},
#   "エラー": {"ValueError": "重複、構造の不正、判定の不足", "OSError": "読み書きできないとき"}
# }
def append_to_registry(registry_path: Path, record: dict, verdict_path: Path | None) -> None:
    registry = load_registry(registry_path)
    entries = registry["entries"]
    if any(entry["model_version"] == record["model_version"] for entry in entries):
        raise ValueError(f"model_version is already registered: {record['model_version']}")
    if entries:
        check_verdict(verdict_path, record, entries[-1])
    entries.append(record)
    registry_path.parent.mkdir(parents=True, exist_ok=True)
    temporary = registry_path.with_name(registry_path.name + ".tmp")
    temporary.write_text(json.dumps(registry, ensure_ascii=True, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    os.replace(temporary, registry_path)


# {
#   "責務": {"main": "コマンドライン引数から登録記録を作り、JSON として標準出力へ書く"},
#   "処理": ["引数を読む", "build_pool_record で記録を作る", "--manifest があれば manifest の sha256 を記録に加える", "--registry があれば pool_registry.json へ追記する", "JSON を標準出力へ書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功時 0、入力の不備や読込失敗時 1、必須引数の欠落など引数の形式の誤りは argparse により 2"},
#   "補足": ["--registry の指定時は --manifest が必須。指定が無ければファイルは書かない（#517）"]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの登録記録を作る")
    parser.add_argument("weight", type=Path, help="重みファイルのパス")
    parser.add_argument("--search-config-hash", required=True)
    parser.add_argument("--orchestrator-config-hash", required=True)
    parser.add_argument("--time-control-config-hash", required=True)
    parser.add_argument("--manifest", type=Path, help="公式 AI manifest のファイル")
    parser.add_argument("--registry", type=Path, help="追記先の pool_registry.json")
    parser.add_argument("--verdict", type=Path, help="yuki_same_compute.py の判定（2件目以降は必須）")
    args = parser.parse_args(argv)
    if args.registry is not None and args.manifest is None:
        parser.error("--registry requires --manifest")
    try:
        record = build_pool_record(
            args.weight,
            args.search_config_hash,
            args.orchestrator_config_hash,
            args.time_control_config_hash,
        )
        if args.manifest is not None:
            record["manifest_sha256"] = sha256_of_file(args.manifest)
        if args.registry is not None:
            append_to_registry(args.registry, record, args.verdict)
    except (ValueError, OSError) as error:
        print(f"yuki_pool: {error}", file=sys.stderr)
        return EXIT_INVALID
    json.dump(record, sys.stdout, ensure_ascii=True, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
