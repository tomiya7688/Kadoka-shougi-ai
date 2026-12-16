#!/usr/bin/env python3
"""エンジン取得インストーラ v1（標準ライブラリのみ）。

使い方:
  python3 tools/engine_installer/install_engines.py list
  python3 tools/engine_installer/install_engines.py install <id> --accept-license [--dest <dir>]

アプリ本体には GPL の成果物を含めず、利用者の環境へ https で取得し、sha256 を検証してから配置する。
終了コード: 0=成功 / 1=失敗 / 2=ライセンス未同意または使い方の誤り。
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import http.client
import json
import os
import re
import shutil
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path, PurePosixPath

DEFAULT_MANIFEST = Path(__file__).resolve().with_name("engines_manifest.json")
USER_AGENT = "kadoka-engine-installer/1"
ENGINE_DIR_ENV = "KADOKA_ENGINE_DIR"
DEFAULT_ENGINE_DIR = "~/.kadoka/engines"
ALLOWED_SCHEMES = ("https",)
CHUNK_SIZE = 64 * 1024
TIMEOUT_SEC = 60
ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
SHA256_RE = re.compile(r"^[0-9a-fA-F]{64}$")
COMMIT_RE = re.compile(r"^[0-9a-fA-F]{40}$")


# {
#   "責務": {"InstallerError": "インストーラの失敗を表す基底例外（終了コード1）"},
#   "処理": ["Exception を継承する"]
# }
class InstallerError(Exception):
    """インストーラの失敗を表す基底例外（終了コード1）。"""


# {
#   "責務": {"ManifestError": "マニフェストの読込または検証に失敗したことを表す"},
#   "処理": ["InstallerError を継承する"]
# }
class ManifestError(InstallerError):
    """マニフェストの読込または検証に失敗したことを表す例外。"""


# {
#   "責務": {"LicenseNotAccepted": "ライセンスへの同意（--accept-license）が無いことを表す（終了コード2）"},
#   "処理": ["InstallerError を継承する"]
# }
class LicenseNotAccepted(InstallerError):
    """ライセンスへの同意（--accept-license）が無いことを表す例外（終了コード2）。"""


# {
#   "責務": {"_require_str": "マニフェスト項目が空でない文字列であることを確かめる"},
#   "処理": ["値が str か確かめる", "空文字でないか確かめる"],
#   "引数": {"obj": "検査する辞書", "key": "項目名", "owner": "エラー表示用のエンジン id"},
#   "戻り値": {"None": "検査を通ったら何も返さない"},
#   "エラー": {"ManifestError": "項目が無い、または文字列でない、または空"}
# }
def _require_str(obj: dict, key: str, owner: str) -> None:
    value = obj.get(key)
    if not isinstance(value, str) or not value.strip():
        raise ManifestError(f"{owner}: 項目 {key} が不正です")


# {
#   "責務": {"_is_safe_relative": "取得元や配置先の相対パスとして安全かを判定する"},
#   "処理": ["空と区切り文字を除外する", "絶対パスと .. を拒否する"],
#   "引数": {"text": "判定する相対パス"},
#   "戻り値": {"safe": "安全な相対パスなら True"}
# }
def _is_safe_relative(text: object) -> bool:
    if not isinstance(text, str) or not text.strip():
        return False
    if "\\" in text or ":" in text:
        return False
    path = PurePosixPath(text)
    return not path.is_absolute() and ".." not in path.parts and len(path.parts) > 0


# {
#   "責務": {"validate_manifest": "マニフェストの構造と値を検証し、エンジン一覧を返す"},
#   "処理": [
#     "engines が1件以上の配列か確かめる",
#     "各エンジンの id を形式と重複の両面で確かめる",
#     "ライセンス・取得確認フラグ・asset_base_url を確かめる",
#     "files の url と install_path が安全な相対パスか確かめる",
#     "sha256 を64桁の16進数、size を0以上の整数として確かめる",
#     "任意項目の source と build があれば、repo・commit・target・edition・target_cpu を確かめる"
#   ],
#   "引数": {"data": "json.load で読んだマニフェストの辞書"},
#   "戻り値": {"engines": "検証済みエンジン辞書の配列"},
#   "エラー": {"ManifestError": "構造や値が仕様に合わない（source・build の不正を含む）"}
# }
def validate_manifest(data: object) -> list[dict]:
    if not isinstance(data, dict):
        raise ManifestError("マニフェストの最上位はオブジェクトである必要があります")
    engines = data.get("engines")
    if not isinstance(engines, list) or not engines:
        raise ManifestError("engines は1件以上の配列である必要があります")
    seen: set[str] = set()
    for entry in engines:
        if not isinstance(entry, dict):
            raise ManifestError("エンジン項目はオブジェクトである必要があります")
        engine_id = entry.get("id")
        if not isinstance(engine_id, str) or not ID_RE.match(engine_id):
            raise ManifestError(f"id の形式が不正です: {engine_id!r}")
        if engine_id in seen:
            raise ManifestError(f"id が重複しています: {engine_id}")
        seen.add(engine_id)
        for key in ("name", "author", "description"):
            _require_str(entry, key, engine_id)
        license_info = entry.get("license")
        if not isinstance(license_info, dict):
            raise ManifestError(f"{engine_id}: license はオブジェクトである必要があります")
        _require_str(license_info, "engine_spdx", engine_id)
        _require_str(license_info, "evaluation_spdx", engine_id)
        if entry.get("license_file_url") is not None:
            _require_str(entry, "license_file_url", engine_id)
        # 任意項目の source（取得元）と build（ビルド情報）は、あれば検査する。
        if entry.get("source") is not None:
            source = entry["source"]
            if not isinstance(source, dict):
                raise ManifestError(f"{engine_id}: source はオブジェクトである必要があります")
            repo = source.get("repo")
            if not isinstance(repo, str) or not repo.startswith("https://"):
                raise ManifestError(f"{engine_id}: source.repo は https で始まる必要があります")
            commit = source.get("commit")
            if not isinstance(commit, str) or not COMMIT_RE.match(commit):
                raise ManifestError(f"{engine_id}: source.commit は40桁の16進数である必要があります")
        if entry.get("build") is not None:
            build = entry["build"]
            if not isinstance(build, dict):
                raise ManifestError(f"{engine_id}: build はオブジェクトである必要があります")
            if build.get("target") != "normal":
                raise ManifestError(f"{engine_id}: build.target は normal である必要があります")
            _require_str(build, "edition", engine_id)
            if build.get("target_cpu") is not None:
                _require_str(build, "target_cpu", engine_id)
        if not isinstance(entry.get("fetch_verified"), bool):
            raise ManifestError(f"{engine_id}: fetch_verified は真偽値である必要があります")
        base = entry.get("asset_base_url")
        if not isinstance(base, str) or not base.endswith("/"):
            raise ManifestError(f"{engine_id}: asset_base_url は / で終わる必要があります")
        files = entry.get("files")
        if not isinstance(files, list) or not files:
            raise ManifestError(f"{engine_id}: files は1件以上の配列である必要があります")
        install_paths: set[str] = set()
        for item in files:
            if not isinstance(item, dict):
                raise ManifestError(f"{engine_id}: files の項目はオブジェクトである必要があります")
            if not _is_safe_relative(item.get("url")):
                raise ManifestError(f"{engine_id}: url が安全な相対パスではありません")
            install_path = item.get("install_path")
            if not _is_safe_relative(install_path):
                raise ManifestError(f"{engine_id}: install_path が安全な相対パスではありません")
            if install_path in install_paths:
                raise ManifestError(f"{engine_id}: install_path が重複しています: {install_path}")
            install_paths.add(install_path)
            sha = item.get("sha256")
            if not isinstance(sha, str) or not SHA256_RE.match(sha):
                raise ManifestError(f"{engine_id}: sha256 は64桁の16進数である必要があります")
            size = item.get("size")
            if not isinstance(size, int) or isinstance(size, bool) or size < 0:
                raise ManifestError(f"{engine_id}: size は0以上の整数である必要があります")
    return engines


# {
#   "責務": {"load_manifest": "マニフェストファイルを読み、検証済みのエンジン一覧を返す"},
#   "処理": ["UTF-8のJSONとして読む", "validate_manifest で検証する"],
#   "引数": {"path": "マニフェストのパス"},
#   "戻り値": {"engines": "検証済みエンジン辞書の配列"},
#   "エラー": {"ManifestError": "JSONとして読めない、または検証に失敗"}
# }
def load_manifest(path: Path) -> list[dict]:
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        raise ManifestError("マニフェストを読めません") from exc
    return validate_manifest(data)


# {
#   "責務": {"find_engine": "id に一致するエンジンを返す"},
#   "処理": ["一覧を先頭から照合する", "見つからなければ例外にする"],
#   "引数": {"engines": "エンジン辞書の配列", "engine_id": "探す id"},
#   "戻り値": {"entry": "一致したエンジン辞書"},
#   "エラー": {"InstallerError": "id が一覧に無い"}
# }
def find_engine(engines: list[dict], engine_id: str) -> dict:
    for entry in engines:
        if entry["id"] == engine_id:
            return entry
    raise InstallerError(f"指定の id が見つかりません: {engine_id}")


# {
#   "責務": {"check_url_allowed": "取得先の URL が許可されたスキームか確かめる"},
#   "処理": ["スキームが許可一覧にあるか確かめる", "ホストが空でないか確かめる"],
#   "引数": {"url": "確かめる URL", "allowed_schemes": "許可するスキームの組"},
#   "戻り値": {"None": "許可されていれば何も返さない"},
#   "エラー": {"InstallerError": "https 以外、またはホストが無い"}
# }
def check_url_allowed(url: str, allowed_schemes: tuple = ALLOWED_SCHEMES) -> None:
    parts = urllib.parse.urlsplit(url)
    if parts.scheme not in allowed_schemes or not parts.netloc:
        raise InstallerError("許可されていない取得先です（https のみ許可）")


# {
#   "責務": {"_SchemeCheckedRedirect": "リダイレクト先のスキームを確かめるハンドラ"},
#   "フィールド": {"allowed": "許可するスキームの組"},
#   "処理": ["リダイレクト先を check_url_allowed で確かめる", "通ったら標準の処理に任せる"],
#   "補足": ["https 以外へのリダイレクトは拒否する"]
# }
class _SchemeCheckedRedirect(urllib.request.HTTPRedirectHandler):
    # {
    #   "責務": {"__init__": "許可するスキームを保持する"},
    #   "引数": {"allowed": "許可するスキームの組"},
    #   "戻り値": {"None": "インスタンスを初期化する"}
    # }
    def __init__(self, allowed: tuple) -> None:
        self.allowed = allowed

    # {
    #   "責務": {"redirect_request": "リダイレクト先が許可されていれば再要求を作る"},
    #   "処理": ["newurl を check_url_allowed で確かめる", "標準の redirect_request に渡す"],
    #   "引数": {"req": "元の要求", "fp": "元の応答", "code": "HTTP状態", "msg": "状態の文言", "headers": "応答ヘッダ", "newurl": "リダイレクト先"},
    #   "戻り値": {"request": "再要求、または標準の戻り値"},
    #   "エラー": {"InstallerError": "リダイレクト先が許可されていない"}
    # }
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        check_url_allowed(newurl, self.allowed)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


# {
#   "責務": {"build_opener": "リダイレクトを確かめる URL オープナーを作る"},
#   "処理": ["_SchemeCheckedRedirect を組み込んだ opener を作る"],
#   "引数": {"allowed_schemes": "許可するスキームの組"},
#   "戻り値": {"opener": "urllib の OpenerDirector"}
# }
def build_opener(allowed_schemes: tuple = ALLOWED_SCHEMES):
    return urllib.request.build_opener(_SchemeCheckedRedirect(allowed_schemes))


# {
#   "責務": {"_sha256_of_file": "ファイルの sha256 を16進数で返す"},
#   "処理": ["チャンクごとに読んでハッシュを更新する"],
#   "引数": {"path": "ハッシュするファイル"},
#   "戻り値": {"digest": "小文字の16進数 sha256"}
# }
def _sha256_of_file(path: Path) -> str:
    hasher = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(CHUNK_SIZE), b""):
            hasher.update(chunk)
    return hasher.hexdigest()


# {
#   "責務": {"_download_to": "1ファイルを取得し、サイズと sha256 を検証して一時ファイルに書く"},
#   "処理": [
#     "User-Agent を付けて要求する",
#     "最終的な取得先のスキームを確かめる",
#     "サイズ上限を超えたら中止する",
#     "サイズと sha256 が一致するか確かめる"
#   ],
#   "引数": {
#     "url": "取得する URL",
#     "expected_size": "期待するバイト数",
#     "expected_sha": "期待する sha256",
#     "target_tmp": "書き出す一時ファイル",
#     "allowed_schemes": "許可するスキームの組",
#     "opener": "URL オープナー",
#     "label": "表示用の相対名（絶対パスや URL は出さない）"
#   },
#   "戻り値": {"None": "検証を通ったら何も返さない"},
#   "エラー": {
#     "InstallerError": "取得失敗、スキーム違反、サイズや sha256 の不一致"
#   },
#   "副作用": {"target_tmp": "取得した内容を書き出す"}
# }
def _download_to(
    url: str,
    expected_size: int,
    expected_sha: str,
    target_tmp: Path,
    allowed_schemes: tuple,
    opener,
    label: str,
) -> None:
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    hasher = hashlib.sha256()
    size = 0
    try:
        with opener.open(request, timeout=TIMEOUT_SEC) as resp:
            # リダイレクトを経た最終的な取得先も確かめる
            check_url_allowed(resp.geturl(), allowed_schemes)
            with open(target_tmp, "wb") as out:
                while True:
                    chunk = resp.read(CHUNK_SIZE)
                    if not chunk:
                        break
                    size += len(chunk)
                    # 期待より大きい場合は途中で止める
                    if size > expected_size:
                        raise InstallerError(f"サイズが期待より大きいため中止しました: {label}")
                    hasher.update(chunk)
                    out.write(chunk)
    except (urllib.error.URLError, http.client.HTTPException, OSError) as exc:
        raise InstallerError(f"取得に失敗しました: {label}") from exc
    if size != expected_size or hasher.hexdigest() != expected_sha.lower():
        raise InstallerError(f"sha256 またはサイズが一致しません: {label}")


# {
#   "責務": {"_write_json_atomic": "JSON を一時ファイル経由で原子的に書く"},
#   "処理": ["同じディレクトリに一時ファイルを作る", "JSON を書いて rename する"],
#   "引数": {"path": "書き出し先", "data": "書く辞書"},
#   "戻り値": {"None": "書き終えたら何も返さない"},
#   "副作用": {"path": "JSON ファイルを置き換える"}
# }
def _write_json_atomic(path: Path, data: dict) -> None:
    fd, tmp = tempfile.mkstemp(dir=str(path.parent), prefix=".installed-", suffix=".tmp")
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump(data, fh, ensure_ascii=False, indent=2)
        fh.write("\n")
    os.replace(tmp, path)


# {
#   "責務": {"show_license": "エンジンのライセンスと注意点を表示する"},
#   "処理": ["エンジン本体と評価関数のライセンスを表示する", "未確認の評価関数と取得先を警告する"],
#   "引数": {"entry": "検証済みのエンジン辞書"},
#   "戻り値": {"None": "表示だけを行う"},
#   "副作用": {"標準出力": "ライセンス表示を書く"}
# }
def show_license(entry: dict) -> None:
    license_info = entry["license"]
    print(f"エンジン: {entry['name']} ({entry['id']})")
    print(f"エンジン本体のライセンス: {license_info['engine_spdx']}")
    print(f"評価関数のライセンス: {license_info['evaluation_spdx']}")
    if entry.get("license_file_url"):
        print(f"ライセンス本文: {entry['license_file_url']}")
    print("取得したファイルは、上記のライセンスに従って利用者が利用します。")
    if license_info["evaluation_spdx"] == "unknown":
        print("警告: 評価関数のライセンスは未確認です。利用前に確認してください。")
    if not entry["fetch_verified"]:
        print("警告: この取得先は未確認です。取得できない場合があります。")


# {
#   "責務": {"install_engine": "1エンジンを取得・検証し、<dest>/<id>/ へ原子的に配置する"},
#   "処理": [
#     "ライセンスを表示し、同意が無ければ拒否する",
#     "全 URL のスキームを確かめる",
#     "同じ sha256 の既存ファイルは再取得しない",
#     "必要なファイルをステージングに取得して検証する",
#     "検証が通った後に install_path へ rename する",
#     "installed.json を原子的に書く",
#     "失敗時はステージングと新規に作った配置先を消す"
#   ],
#   "引数": {
#     "engines": "検証済みエンジン辞書の配列",
#     "engine_id": "取得するエンジンの id",
#     "dest_root": "配置の基点ディレクトリ",
#     "accept_license": "ライセンスに同意したか",
#     "allowed_schemes": "許可するスキームの組",
#     "opener": "URL オープナー（省略時は build_opener）"
#   },
#   "戻り値": {"target_root": "配置先ディレクトリ <dest>/<id>"},
#   "エラー": {
#     "LicenseNotAccepted": "同意が無い",
#     "InstallerError": "取得・検証・配置のいずれかが失敗"
#   },
#   "副作用": {"dest_root": "エンジンのファイルと installed.json を作る"},
#   "補足": ["既存の installed.json 以外のファイルは、失敗時に削除しない（新規に作った配置先のみ削除）"]
# }
def install_engine(
    engines: list[dict],
    engine_id: str,
    dest_root: Path,
    accept_license: bool,
    allowed_schemes: tuple = ALLOWED_SCHEMES,
    opener=None,
) -> Path:
    entry = find_engine(engines, engine_id)
    show_license(entry)
    if not accept_license:
        raise LicenseNotAccepted("ライセンスに同意していません（--accept-license が必要です）")
    base = entry["asset_base_url"]
    for item in entry["files"]:
        check_url_allowed(urllib.parse.urljoin(base, item["url"]), allowed_schemes)
    if opener is None:
        opener = build_opener(allowed_schemes)

    dest_root = Path(dest_root)
    target_root = dest_root / engine_id
    dest_root.mkdir(parents=True, exist_ok=True)
    created_target = not target_root.exists()

    # 取得が必要かどうかを先に決める（同じ sha256 の既存ファイルは再取得しない）
    plan: list[tuple[dict, bool]] = []
    for item in entry["files"]:
        final = target_root / item["install_path"]
        reuse = final.is_file() and _sha256_of_file(final) == item["sha256"].lower()
        plan.append((item, not reuse))
        print(f"{'既存のため再取得しません' if reuse else '取得します'}: {item['install_path']}")

    staging = Path(tempfile.mkdtemp(prefix=f".{engine_id}-", dir=str(dest_root)))
    placed: list[Path] = []
    try:
        staged: list[tuple[Path, Path]] = []
        for index, (item, need) in enumerate(plan):
            if not need:
                continue
            tmp = staging / f"{index}.part"
            label = f"{engine_id}/{item['install_path']}"
            _download_to(
                urllib.parse.urljoin(base, item["url"]),
                item["size"],
                item["sha256"],
                tmp,
                allowed_schemes,
                opener,
                label,
            )
            staged.append((tmp, target_root / item["install_path"]))

        # 全ファイルの検証が終わってから配置する
        target_root.mkdir(parents=True, exist_ok=True)
        for tmp, final in staged:
            final.parent.mkdir(parents=True, exist_ok=True)
            os.replace(tmp, final)
            placed.append(final)

        record = {
            "id": engine_id,
            "installed_at": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"),
            "files": [
                {
                    "install_path": item["install_path"],
                    "sha256": item["sha256"].lower(),
                    "size": item["size"],
                }
                for item in entry["files"]
            ],
            "license": {
                "engine_spdx": entry["license"]["engine_spdx"],
                "evaluation_spdx": entry["license"]["evaluation_spdx"],
            },
        }
        _write_json_atomic(target_root / "installed.json", record)
    except BaseException:
        # 配置途中の成果物と、今回新しく作った配置先を残さない
        for final in placed:
            final.unlink(missing_ok=True)
        if created_target:
            shutil.rmtree(target_root, ignore_errors=True)
        raise
    finally:
        shutil.rmtree(staging, ignore_errors=True)
    print(f"配置が完了しました: {engine_id}")
    return target_root


# {
#   "責務": {"resolve_dest": "配置の基点ディレクトリを決める"},
#   "処理": ["--dest が指定されていれば使う", "環境変数 KADOKA_ENGINE_DIR があれば使う", "既定の ~/.kadoka/engines を使う"],
#   "引数": {"arg": "--dest の値（無ければ None）"},
#   "戻り値": {"dest": "配置の基点ディレクトリ"}
# }
def resolve_dest(arg: str | None) -> Path:
    if arg:
        return Path(arg).expanduser()
    env_value = os.environ.get(ENGINE_DIR_ENV)
    if env_value:
        return Path(env_value).expanduser()
    return Path(DEFAULT_ENGINE_DIR).expanduser()


# {
#   "責務": {"build_parser": "list と install のコマンドライン定義を作る"},
#   "処理": ["サブコマンド list と install を登録する", "install の --accept-license と --dest を定義する"],
#   "引数": {},
#   "戻り値": {"parser": "argparse のパーサ"}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="エンジン取得インストーラ v1")
    sub = parser.add_subparsers(dest="command", required=True)
    list_parser = sub.add_parser("list", help="マニフェストのエンジン一覧を表示する")
    list_parser.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    install_parser = sub.add_parser("install", help="エンジンを取得して配置する")
    install_parser.add_argument("engine_id")
    install_parser.add_argument("--accept-license", action="store_true", help="ライセンスに同意する")
    install_parser.add_argument("--dest", default=None, help="配置の基点（既定は ~/.kadoka/engines）")
    install_parser.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    return parser


# {
#   "責務": {"main": "コマンドを実行し、終了コードを返す"},
#   "処理": ["引数を解析する", "list か install を実行する", "例外を終了コードに変換する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"code": "終了コード（0/1/2）"},
#   "エラー": {"LicenseNotAccepted": "終了コード2にする", "InstallerError": "終了コード1にする"}
# }
def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        engines = load_manifest(Path(args.manifest))
        if args.command == "list":
            print("id\t名前\tエンジン\t評価関数\t取得確認")
            for entry in engines:
                verified = "確認済み" if entry["fetch_verified"] else "未確認"
                print(
                    f"{entry['id']}\t{entry['name']}\t{entry['license']['engine_spdx']}\t"
                    f"{entry['license']['evaluation_spdx']}\t{verified}"
                )
            return 0
        install_engine(
            engines,
            args.engine_id,
            resolve_dest(args.dest),
            args.accept_license,
        )
        return 0
    except LicenseNotAccepted as exc:
        print(f"拒否しました: {exc}", file=sys.stderr)
        return 2
    except InstallerError as exc:
        print(f"エラー: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
