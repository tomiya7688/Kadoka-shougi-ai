#!/usr/bin/env python3
"""公式ユキムラの AI Pool 登録記録を作成・照合し、指定時に登録簿を更新する CLI（#517）。"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import tempfile
import re
import stat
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
def is_valid_hash(value: object) -> bool:
    return isinstance(value, str) and HASH_PATTERN.fullmatch(value) is not None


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
#   "責務": {"verify_pool_record": "登録記録が重みファイルと一致し、model_version を再現できるかを検査する（#517）"},
#   "処理": ["必須の 4 フィールドの有無を確かめる", "各 hash の形式を検査する", "重みファイルの sha256 を求めて weight_sha256 と比べる", "model_version を再計算して比べる"],
#   "引数": {
#     "record": "登録記録の辞書（build_pool_record の出力と同じ形式）",
#     "weight_path": "検査対象の重みファイルのパス"
#   },
#   "戻り値": {"problems": "不一致の説明の一覧。空なら検査に合格"},
#   "エラー": {"OSError": "重みファイルを読めないとき"},
#   "補足": ["実重みが main に無いため、実エントリの検査は重みを作った後に行う（Issue #517）"]
# }
def verify_pool_record(record: dict, weight_path: Path) -> list[str]:
    problems: list[str] = []
    required = (
        "weight_sha256",
        "search_config_hash",
        "orchestrator_config_hash",
        "time_control_config_hash",
        "model_version",
    )
    for name in required:
        if name not in record:
            problems.append(f"{name} がありません")
    if problems:
        return problems
    for name in (
        "search_config_hash",
        "orchestrator_config_hash",
        "time_control_config_hash",
    ):
        if not is_valid_hash(record[name]):
            problems.append(f"{name} の形式が不正です")
    if not is_valid_hash(record["weight_sha256"]):
        problems.append("weight_sha256 の形式が不正です")
        return problems
    actual = sha256_of_file(weight_path)
    if actual != record["weight_sha256"]:
        problems.append(
            f"重みの sha256 が一致しません: 記録={record['weight_sha256']} 実際={actual}"
        )
    if record["model_version"] != model_version_of(record["weight_sha256"]):
        problems.append("model_version が weight_sha256 から再現できません")
    return problems


# {
#   "責務": {"run_verify": "登録記録 JSON を読み、重みファイルと照合して結果を標準エラーへ書く（#517）"},
#   "処理": ["記録 JSON を読む", "verify_pool_record で検査する", "不一致があれば各行を標準エラーへ書く"],
#   "引数": {"record_path": "登録記録 JSON のパス", "weight_path": "重みファイルのパス"},
#   "戻り値": {"exit_code": "一致なら 0、不一致または読込失敗なら 1"},
#   "エラー": {"OSError": "記録 JSON または重みを読めないとき（終了コード 1 に変換する）"},
#   "補足": ["JSON の構文が不正な場合も終了コード 1 にする（json.JSONDecodeError は ValueError の子）"]
# }
def run_verify(record_path: Path, weight_path: Path) -> int:
    try:
        record = json.loads(record_path.read_text(encoding="utf-8"))
    except (ValueError, OSError) as error:
        print(f"yuki_pool: {error}", file=sys.stderr)
        return EXIT_INVALID
    if not isinstance(record, dict):
        print(
            "yuki_pool: 登録記録は JSON オブジェクトである必要があります",
            file=sys.stderr,
        )
        return EXIT_INVALID
    try:
        problems = verify_pool_record(record, weight_path)
    except (ValueError, OSError) as error:
        print(f"yuki_pool: {error}", file=sys.stderr)
        return EXIT_INVALID
    for problem in problems:
        print(f"yuki_pool: {problem}", file=sys.stderr)
    return EXIT_INVALID if problems else EXIT_OK


# {
#   "責務": {"register_pool_record": "重みと manifest の識別情報を登録簿へ安全に追加する"},
#   "処理": ["manifest の形式とハッシュを確認する", "排他取得後に既存登録簿を検査する", "一時ファイルから置換する"],
#   "補足": ["同一記録の再登録は変更しない。競合や不正な登録簿は保存せず失敗する"]
# }
# {
#   "責務": {"valid_pool_record": "登録記録のフィールドとハッシュ、モデル版の整合を検査する"},
#   "処理": ["必須フィールドと形式を確認する", "重みからモデル版を再現する"]
# }
def valid_pool_record(record: object) -> bool:
    fields = (
        "weight_sha256",
        "search_config_hash",
        "orchestrator_config_hash",
        "time_control_config_hash",
    )
    return (
        isinstance(record, dict)
        and set(record) == set(fields) | {"model_version"}
        and all(is_valid_hash(record[field]) for field in fields)
        and record["model_version"] == model_version_of(record["weight_sha256"])
    )


# {
#   "責務": {"read_registry": "通常ファイルを開き、検査した同じファイルから JSON を読む"},
#   "処理": ["リンクを拒否する", "開いたファイルの識別情報を照合する"]
# }
# {
#   "責務": {"reject_duplicate_keys": "登録簿 JSON の重複キーを拒否する"},
#   "処理": ["キーを順に確認し、重複があれば失敗する"]
# }
def reject_duplicate_keys(pairs: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate registry key: {key}")
        result[key] = value
    return result


def read_registry(path: Path) -> object:
    before = path.lstat()
    if not stat.S_ISREG(before.st_mode):
        raise ValueError("registry must be a regular file")
    flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_BINARY", 0)
    with os.fdopen(os.open(path, flags), "rb") as stream:
        opened = os.fstat(stream.fileno())
        if not stat.S_ISREG(opened.st_mode) or not os.path.samestat(before, opened):
            raise ValueError("registry changed while opening")
        return json.load(stream, object_pairs_hook=reject_duplicate_keys)


def register_pool_record(
    record: dict, manifest_path: Path, registry_path: Path
) -> None:
    if not valid_pool_record(record):
        raise ValueError("invalid pool record")
    with manifest_path.open("rb") as stream:
        manifest_bytes = stream.read(4 * 1024 * 1024 + 1)
    if len(manifest_bytes) > 4 * 1024 * 1024:
        raise ValueError("manifest exceeds 4 MiB")
    manifest = json.loads(manifest_bytes)
    if (
        not isinstance(manifest, dict)
        or manifest.get("format") != "kadoka.best_manifest.v1"
        or manifest.get("layer") != "full"
    ):
        raise ValueError("manifest must be a full kadoka.best_manifest.v1")
    checkpoint = manifest.get("checkpoint")
    model = manifest.get("model")
    if (
        not isinstance(model, dict)
        or model.get("id") != "official.yuki"
        or not isinstance(checkpoint, dict)
        or not isinstance(checkpoint.get("id"), str)
        or not checkpoint["id"]
        or checkpoint.get("version") != record["model_version"]
    ):
        raise ValueError(
            "manifest must reference the yuki model and matching weight version"
        )
    entry = {
        "record": record,
        "manifest_sha256": HASH_PREFIX + hashlib.sha256(manifest_bytes).hexdigest(),
    }
    if registry_path.resolve() == manifest_path.resolve():
        raise ValueError("registry must differ from manifest")
    if registry_path.is_symlink():
        raise ValueError("registry must not be a symbolic link")
    registry_path.parent.mkdir(parents=True, exist_ok=True)
    lock_path = registry_path.with_name(registry_path.name + ".lock")
    try:
        lock_fd = os.open(lock_path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    except FileExistsError as error:
        raise ValueError(
            "registry is locked; inspect the active writer before removing a stale lock"
        ) from error
    temporary = None
    committed = False
    try:
        os.close(lock_fd)
        if registry_path.is_symlink():
            raise ValueError("registry must not be a symbolic link")
        if registry_path.exists():
            registry = read_registry(registry_path)
        else:
            registry = {"schema_version": 1, "entries": []}
        if (
            not isinstance(registry, dict)
            or set(registry) != {"schema_version", "entries"}
            or type(registry["schema_version"]) is not int
            or registry["schema_version"] != 1
            or not isinstance(registry["entries"], list)
        ):
            raise ValueError("unsupported registry format")
        seen = set()
        already_registered = False
        for existing in registry["entries"]:
            if not isinstance(existing, dict) or set(existing) != {
                "record",
                "manifest_sha256",
            }:
                raise ValueError("invalid registry entry")
            stored = existing["record"]
            fields = (
                "weight_sha256",
                "search_config_hash",
                "orchestrator_config_hash",
                "time_control_config_hash",
            )
            if not valid_pool_record(stored) or not is_valid_hash(
                existing["manifest_sha256"]
            ):
                raise ValueError("invalid registry record")
            identity = tuple(stored[field] for field in fields)
            if identity in seen:
                raise ValueError("duplicate registry record")
            seen.add(identity)
            if stored == record:
                if existing != entry:
                    raise ValueError(
                        "record already registered with a different manifest"
                    )
                already_registered = True
        if already_registered:
            return
        registry["entries"].append(entry)
        with tempfile.NamedTemporaryFile(
            mode="w", encoding="utf-8", dir=registry_path.parent, delete=False
        ) as stream:
            temporary = Path(stream.name)
            json.dump(registry, stream, ensure_ascii=True, indent=2, sort_keys=True)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, registry_path)
        committed = True
        temporary = None
    finally:
        try:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
        finally:
            try:
                lock_path.unlink()
            except OSError as error:
                state = "updated" if committed else "unchanged"
                raise ValueError(
                    f"registry {state}; lock removal failed, inspect the writer before removing {lock_path}"
                ) from error


# {
#   "責務": {"main": "コマンドライン引数から登録記録を作り、JSON として標準出力へ書く"},
#   "処理": ["引数を読む", "build_pool_record で記録を作る", "JSON を標準出力へ書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功時 0、入力の不備や読込失敗時 1、必須引数の欠落など引数の形式の誤りは argparse により 2"},
#   "補足": ["登録先は --register-registry と --manifest を明示した場合に更新する（#517）"]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="ユキムラの登録記録を作る")
    parser.add_argument("weight", type=Path, help="重みファイルのパス")
    parser.add_argument("--search-config-hash")
    parser.add_argument("--orchestrator-config-hash")
    parser.add_argument("--time-control-config-hash")
    parser.add_argument(
        "--verify",
        type=Path,
        metavar="RECORD_JSON",
        help="登録記録 JSON を重みファイルと照合する（一致で 0、不一致で 1）",
    )
    parser.add_argument("--register-registry", type=Path, help="登録先の JSON ファイル")
    parser.add_argument(
        "--manifest", type=Path, help="登録する full manifest の JSON ファイル"
    )
    args = parser.parse_args(argv)
    if args.verify is not None and args.register_registry is not None:
        parser.error("--verify と --register-registry は同時に指定できません")
    if (args.register_registry is None) != (args.manifest is None):
        parser.error("--register-registry と --manifest は両方指定してください")
    if args.verify is not None:
        return run_verify(args.verify, args.weight)
    missing = [
        flag
        for flag, value in (
            ("--search-config-hash", args.search_config_hash),
            ("--orchestrator-config-hash", args.orchestrator_config_hash),
            ("--time-control-config-hash", args.time_control_config_hash),
        )
        if value is None
    ]
    if missing:
        print(f"yuki_pool: {', '.join(missing)} が必要です", file=sys.stderr)
        return EXIT_INVALID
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
    if args.register_registry is not None:
        if args.register_registry.resolve() == args.weight.resolve():
            print("yuki_pool: registry must differ from weight", file=sys.stderr)
            return EXIT_INVALID
        try:
            register_pool_record(record, args.manifest, args.register_registry)
        except (ValueError, OSError) as error:
            print(f"yuki_pool: {error}", file=sys.stderr)
            return EXIT_INVALID
    json.dump(record, sys.stdout, ensure_ascii=True, indent=2, sort_keys=True)
    sys.stdout.write("\n")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
