#!/usr/bin/env python3
"""雪の村の死神ユキムラの checkpoint 版管理（Issue #305 完了条件「checkpoint/versioning」）。

版は <root>/<version>/network.json（kadoka.yuki_nnue.v1 のバイト列そのまま）と meta.json で表す。
親の版を記録して系譜をたどれるようにし、verify で sha256 と系譜と読込みを確かめる。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

from yuki_nnue import NnueError, load_network

INDEX_FORMAT = "kadoka.yuki_checkpoint_index.v1"
META_FORMAT = "kadoka.yuki_checkpoint_meta.v1"
NETWORK_NAME = "network.json"
META_NAME = "meta.json"
VERSION_PATTERN = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$")
NO_PARENT = "none"
EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"CheckpointError": "版管理の不備（版名の重複・親の不在・改ざん）を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CheckpointError": "版の追加・検査で不備が見つかったとき送出される"}
# }
class CheckpointError(Exception):
    pass


# {
#   "責務": {"sha256_bytes": "バイト列の sha256 を 16 進文字列で返す"},
#   "処理": ["hashlib で計算する"],
#   "引数": {"data": "ハッシュするバイト列"},
#   "戻り値": {"digest": "64 文字の 16 進文字列"}
# }
def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


# {
#   "責務": {"read_index": "版の一覧（index.json）を読む。無ければ空の一覧を返す"},
#   "処理": ["index.json が無ければ空の versions を返す", "あれば形式と versions の配列を検査する"],
#   "引数": {"root": "版管理のフォルダ"},
#   "戻り値": {"versions": "版名の配列（追加順）"},
#   "エラー": {"CheckpointError": "読めない、形式が違う、または versions が配列でないとき"}
# }
def read_index(root: Path) -> list[str]:
    path = root / "index.json"
    if not path.exists():
        return []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise CheckpointError(f"index.json を読めません: {path} ({error})") from error
    if not isinstance(data, dict) or data.get("format") != INDEX_FORMAT or not isinstance(data.get("versions"), list):
        raise CheckpointError(f"index.json の形式が不正です: {path}")
    return list(data["versions"])


# {
#   "責務": {"write_index": "版の一覧を index.json へ書く"},
#   "処理": ["format と versions を JSON にする", "root の index.json を置き換える"],
#   "引数": {"root": "版管理のフォルダ", "versions": "版名の配列（追加順）"},
#   "戻り値": {"none": "なし"},
#   "副作用": "index.json を書く",
#   "エラー": {"CheckpointError": "書き込みに失敗したとき"}
# }
def write_index(root: Path, versions: list[str]) -> None:
    data = {"format": INDEX_FORMAT, "versions": versions}
    try:
        (root / "index.json").write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    except OSError as error:
        raise CheckpointError(f"index.json を書けません: {error}") from error


# {
#   "責務": {"add_version": "検査済みの重みを新しい版として登録する（既存の版は上書きしない）"},
#   "処理": ["版名を検査する", "重みを読んで検査する", "親が none か既存の版か検査する", "network.json と meta.json を新規に書く", "index.json に追記する"],
#   "引数": {"root": "版管理のフォルダ", "network_path": "登録する重みファイル", "version": "版名", "parent": "親の版名、初版は none", "note": "メモ（任意の文字列）"},
#   "戻り値": {"meta": "登録した meta の辞書"},
#   "副作用": "root 配下に版のフォルダと index.json を作る",
#   "エラー": {"CheckpointError": "版名の形式・重複・親の不在、重みの不備があるとき"}
# }
def add_version(root: Path, network_path: Path, version: str, parent: str, note: str) -> dict:
    if not VERSION_PATTERN.match(version):
        raise CheckpointError(f"版名の形式が不正です: {version}")
    try:
        data = network_path.read_bytes()
    except OSError as error:
        raise CheckpointError(f"重みを読めません: {network_path} ({error})") from error
    try:
        load_network(network_path)
    except NnueError as error:
        raise CheckpointError(f"重みの検査に失敗しました: {error}") from error
    root.mkdir(parents=True, exist_ok=True)
    versions = read_index(root)
    if version in versions:
        raise CheckpointError(f"版は既に存在します（上書きしません）: {version}")
    if parent != NO_PARENT and parent not in versions:
        raise CheckpointError(f"親の版がありません: {parent}")
    if parent == NO_PARENT and versions:
        raise CheckpointError("初版以外は親の版を指定してください")
    folder = root / version
    folder.mkdir()
    (folder / NETWORK_NAME).write_bytes(data)
    meta = {
        "format": META_FORMAT,
        "version": version,
        "parent": None if parent == NO_PARENT else parent,
        "sha256": sha256_bytes(data),
        "note": note,
    }
    (folder / META_NAME).write_text(json.dumps(meta, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    write_index(root, versions + [version])
    return meta


# {
#   "責務": {"verify_versions": "全版について、sha256・系譜・読込みを確かめて問題の一覧を返す"},
#   "処理": ["index の各版の meta.json を読む", "network.json の sha256 と meta の sha256 を比べる", "親が index の前の版にあるか確かめる", "重みを読めるか確かめる"],
#   "引数": {"root": "版管理のフォルダ"},
#   "戻り値": {"problems": "問題の説明の配列（空なら正常）"}
# }
def verify_versions(root: Path) -> list[str]:
    problems: list[str] = []
    versions = read_index(root)
    seen: list[str] = []
    for version in versions:
        folder = root / version
        try:
            meta = json.loads((folder / META_NAME).read_text(encoding="utf-8"))
            data = (folder / NETWORK_NAME).read_bytes()
        except (OSError, json.JSONDecodeError) as error:
            problems.append(f"{version}: 版のファイルを読めません ({error})")
            seen.append(version)
            continue
        if meta.get("sha256") != sha256_bytes(data):
            problems.append(f"{version}: sha256 が一致しません（改ざんまたは破損）")
        parent = meta.get("parent")
        if parent is not None and parent not in seen:
            problems.append(f"{version}: 親 {parent} が先に登録されていません")
        try:
            load_network(folder / NETWORK_NAME)
        except NnueError as error:
            problems.append(f"{version}: 重みを読めません ({error})")
        seen.append(version)
    return problems


# {
#   "責務": {"main": "版管理の CLI（add・list・verify）を実行する"},
#   "処理": ["引数を読む", "add は add_version で登録する", "list は版の一覧を表示する", "verify は verify_versions の結果を表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、検査の不備や入力の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの checkpoint 版管理")
    sub = parser.add_subparsers(dest="command", required=True)
    add = sub.add_parser("add", help="重みを新しい版として登録する")
    add.add_argument("--root", required=True, type=Path)
    add.add_argument("--network", required=True, type=Path)
    add.add_argument("--version", required=True)
    add.add_argument("--parent", required=True, help="親の版名。初版だけ none")
    add.add_argument("--note", default="")
    listing = sub.add_parser("list", help="版の一覧を表示する")
    listing.add_argument("--root", required=True, type=Path)
    verify = sub.add_parser("verify", help="全版の sha256・系譜・読込みを検査する")
    verify.add_argument("--root", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "add":
            meta = add_version(args.root, args.network, args.version, args.parent, args.note)
            print(json.dumps(meta, ensure_ascii=False, indent=2))
        elif args.command == "list":
            for version in read_index(args.root):
                print(version)
        else:
            problems = verify_versions(args.root)
            for problem in problems:
                print(f"エラー: {problem}", file=sys.stderr)
            if problems:
                return EXIT_INVALID
            print("OK")
    except CheckpointError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
