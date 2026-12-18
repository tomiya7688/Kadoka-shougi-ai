#!/usr/bin/env python3
"""雪の村の死神ユキムラを AI Pool の登録記録へ入れる CLI（Issue #305 完了条件「AI Pool / League登録」）。AI Pool の正式な保存先は未確定のため、登録先ファイルは利用者が必ず指定する。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from yuki_manifest import (
    AI_ID,
    AI_NAME,
    ISSUE_NUMBER,
    ManifestError,
    file_sha256,
    load_manifest,
)
from yuki_nnue import NnueError, load_network

REGISTRY_SCHEMA = "kadoka.yuki_pool_registry"
REGISTRY_SCHEMA_VERSION = 1
STATUS_REGISTERED = "registered"
EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"PoolError": "登録の不備（重み不一致・登録先の不備）を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"PoolError": "manifest と重みの sha256 が一致しないとき、または登録先が壊れているとき送出される"}
# }
class PoolError(Exception):
    pass


# {
#   "責務": {"build_entry": "manifest と重みファイルを照合し、登録記録の1件を作る"},
#   "処理": ["重みファイルを検査して読む", "manifest の sha256 と重みの sha256 が一致するか検査する", "manifest と重みのハッシュを記録する"],
#   "引数": {"manifest_path": "検査済みの manifest のパス", "weights_path": "manifest に書かれた重みファイルのパス"},
#   "戻り値": {"entry": "登録記録の辞書"},
#   "エラー": {"PoolError": "重みが不正、または sha256 が一致しないとき", "ManifestError": "manifest が検査に通らないとき"}
# }
def build_entry(manifest_path: Path, weights_path: Path) -> dict:
    manifest = load_manifest(manifest_path)
    try:
        load_network(weights_path)
    except NnueError as error:
        raise PoolError(f"重みファイルが不正です: {error}") from error
    actual = file_sha256(weights_path)
    expected = manifest["evaluation"]["weights"]["sha256"]
    if actual != expected:
        raise PoolError(f"重みの sha256 が manifest と一致しません（manifest={expected}、実際={actual}）")
    return {
        "id": AI_ID,
        "display_name": AI_NAME,
        "issue": ISSUE_NUMBER,
        "version": manifest["version"],
        "manifest_sha256": file_sha256(manifest_path),
        "weights_sha256": actual,
        "status": STATUS_REGISTERED,
    }


# {
#   "責務": {"register": "登録記録の1件を登録先ファイルへ入れる（同じ id の記録は置き換える）"},
#   "処理": ["登録先が無ければ空の登録簿を作る", "同じ id の記録を取り除く", "新しい記録を末尾に加えて書き出す"],
#   "引数": {"registry_path": "登録先ファイル", "entry": "build_entry が作った記録"},
#   "戻り値": {"registry": "書き出した登録簿の辞書"},
#   "副作用": "registry_path のファイルを作るか上書きする",
#   "エラー": {"PoolError": "登録先が壊れている（JSON でない、形式が違う）とき"}
# }
def register(registry_path: Path, entry: dict) -> dict:
    if registry_path.exists():
        try:
            with open(registry_path, encoding="utf-8") as f:
                registry = json.load(f)
        except (OSError, json.JSONDecodeError) as error:
            raise PoolError(f"登録先を読めません: {registry_path} ({error})") from error
        if not isinstance(registry, dict) or registry.get("schema") != REGISTRY_SCHEMA or not isinstance(registry.get("entries"), list):
            raise PoolError(f"登録先の形式が {REGISTRY_SCHEMA} ではありません: {registry_path}")
    else:
        registry = {"schema": REGISTRY_SCHEMA, "schema_version": REGISTRY_SCHEMA_VERSION, "entries": []}
    registry["entries"] = [e for e in registry["entries"] if not (isinstance(e, dict) and e.get("id") == entry["id"])]
    registry["entries"].append(entry)
    with open(registry_path, "w", encoding="utf-8") as f:
        json.dump(registry, f, ensure_ascii=False, indent=2)
        f.write("\n")
    return registry


# {
#   "責務": {"main": "manifest と重みを照合して、登録先へ登録する CLI を実行する"},
#   "処理": ["引数を読む", "build_entry で照合する", "register で書き出す"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、検査や入力の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラを AI Pool の登録記録へ入れます")
    parser.add_argument("--manifest", required=True, type=Path, help="公式 AI manifest")
    parser.add_argument("--weights", required=True, type=Path, help="manifest に書かれた NNUE 重みファイル")
    parser.add_argument("--registry", required=True, type=Path, help="登録先ファイル（保存先は未確定のため必ず指定する）")
    args = parser.parse_args(argv)
    try:
        entry = build_entry(args.manifest, args.weights)
        register(args.registry, entry)
    except (PoolError, ManifestError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    except OSError as error:
        print(f"エラー: 入出力に失敗しました: {error}", file=sys.stderr)
        return EXIT_INVALID
    print(f"登録しました: {args.registry}")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
