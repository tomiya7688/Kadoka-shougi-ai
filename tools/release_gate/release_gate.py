#!/usr/bin/env python3
"""配布物の release gate。検証できない成果物がある場合は終了コード 1 で止めます（Issue #152）。"""

import argparse
import hashlib
import re
import subprocess
import sys
import tarfile
from pathlib import Path, PurePosixPath

MANIFEST = "SHA256SUMS"
# 検証方式がある成果物だけを通す。.exe / .msi / .apk / .dmg / .whl などは方式を実装するまで拒否する（#152）。
ALLOWED_SUFFIXES = (".tar.gz",)
ALLOWED_NAMES = ("VERIFY.md",)
SECRET_SUFFIXES = (".pfx", ".p12", ".jks", ".keystore", ".key", ".pvk", ".p8", ".snk")
PRIVATE_KEY = re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----")
MANIFEST_LINE = re.compile(r"([0-9a-f]{64}) [ *](.+)")


# {
#   "責務": "release を止める理由を表す。",
#   "処理": "例外として呼び出し元へ理由の文字列を渡す。"
# }
class GateError(Exception):
    pass


# {
#   "責務": "ファイル名と内容から、秘密鍵・署名用の鍵ストアかを判定する。",
#   "処理": "拡張子の一覧と照合し、次に内容から PEM / PGP の秘密鍵の見出しを探す。",
#   "引数": {"name": "ファイル名", "data": "ファイルの内容"},
#   "戻り値": "秘密情報と判定した場合は True"
# }
def is_secret(name, data):
    return name.lower().endswith(SECRET_SUFFIXES) or PRIVATE_KEY.search(data) is not None


# {
#   "責務": "SHA256SUMS を読み、ファイル名と checksum の対応を作る。",
#   "処理": "各行の形式、ディレクトリを含まない名前、重複の無いことを確かめる。",
#   "引数": {"path": "SHA256SUMS の場所"},
#   "戻り値": "ファイル名をキー、16進の SHA-256 を値にした辞書",
#   "エラー": "読めない、形式が違う、名前が重複する場合は GateError"
# }
def read_manifest(path):
    if path.is_symlink() or not path.is_file():
        raise GateError(f"{MANIFEST} がありません")
    entries = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        match = MANIFEST_LINE.fullmatch(line)
        if not match:
            raise GateError(f"{MANIFEST} の行の形式が不正です: {line!r}")
        digest, name = match.groups()
        if "/" in name or "\\" in name or name in (".", "..", MANIFEST):
            raise GateError(f"{MANIFEST} に使えない名前があります: {name!r}")
        if name in entries:
            raise GateError(f"{MANIFEST} に重複した名前があります: {name}")
        entries[name] = digest
    return entries


# {
#   "責務": "archive の中に秘密情報が入っていないことを確かめる。",
#   "処理": "全ての通常ファイルを展開せずに読み、is_secret で判定する。",
#   "引数": {"path": "tar.gz の場所"},
#   "エラー": "秘密情報がある、または archive として読めない場合は GateError"
# }
def check_archive(path):
    try:
        with tarfile.open(path, "r:gz") as archive:
            for member in archive:
                if not member.isfile():
                    continue
                data = archive.extractfile(member).read()
                if is_secret(PurePosixPath(member.name).name, data):
                    raise GateError(f"archive に秘密情報があります: {path.name}: {member.name}")
    except (tarfile.TarError, OSError, EOFError) as error:
        raise GateError(f"archive を読めません: {path.name}: {error}") from error


# {
#   "責務": "配布ディレクトリの全ファイルが checksum と attestation で検証できることを確かめる。",
#   "処理": "manifest との過不足、成果物の種類、SHA-256、archive の中身を確かめた後、manifest を含む全ファイルの attestation を署名 workflow を指定して検証する。",
#   "引数": {
#     "dist": "配布ディレクトリ",
#     "repo": "owner/repo",
#     "signer_workflow": "署名したはずの workflow（owner/repo/.github/workflows/名前）",
#     "run": "コマンドを実行する関数（試験で差し替える）"
#   },
#   "戻り値": "検証したファイル名の一覧",
#   "エラー": "1件でも検証できない場合は GateError"
# }
def verify_dist(dist, repo, signer_workflow, run=subprocess.run):
    dist = Path(dist)
    if not dist.is_dir():
        raise GateError(f"配布ディレクトリがありません: {dist}")
    entries = read_manifest(dist / MANIFEST)
    present = set()
    for path in dist.iterdir():
        if path.is_symlink() or not path.is_file():
            raise GateError(f"通常ファイル以外があります: {path.name}")
        if path.name != MANIFEST:
            present.add(path.name)
    if present != set(entries):
        raise GateError(f"{MANIFEST} と配布ファイルが一致しません: {sorted(present ^ set(entries))}")
    if not any(name.endswith(ALLOWED_SUFFIXES) for name in entries):
        raise GateError("配布する archive がありません")
    for name, digest in sorted(entries.items()):
        if not (name.endswith(ALLOWED_SUFFIXES) or name in ALLOWED_NAMES):
            raise GateError(f"検証方式の無い種類の成果物です: {name}")
        data = (dist / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise GateError(f"SHA-256 が一致しません: {name}")
        if name.endswith(ALLOWED_SUFFIXES):
            check_archive(dist / name)
    verified = sorted(entries) + [MANIFEST]
    for name in verified:
        command = ["gh", "attestation", "verify", str(dist / name),
                   "--repo", repo, "--signer-workflow", signer_workflow]
        try:
            code = run(command).returncode
        except OSError as error:
            raise GateError(f"gh を実行できません: {error}") from error
        if code != 0:
            raise GateError(f"attestation を検証できません: {name}")
    return verified


# {
#   "責務": "リポジトリで追跡しているファイルに秘密鍵・鍵ストアが無いことを確かめる。",
#   "処理": "git ls-files の全ファイルを is_secret で判定する。値は出力せず、パスだけを示す。",
#   "引数": {"root": "リポジトリの場所"},
#   "戻り値": "確かめたファイル数",
#   "エラー": "秘密情報がある、または一覧を取れない場合は GateError"
# }
def scan_repository(root):
    root = Path(root)
    result = subprocess.run(["git", "-C", str(root), "ls-files", "-z"], capture_output=True)
    if result.returncode != 0:
        raise GateError("git ls-files に失敗しました")
    names = [raw.decode("utf-8", "surrogateescape") for raw in result.stdout.split(b"\0") if raw]
    found = []
    for name in names:
        path = root / name
        if path.is_file() and not path.is_symlink() and is_secret(path.name, path.read_bytes()):
            found.append(name)
    if found:
        raise GateError(f"秘密情報と判定したファイルがあります: {found}")
    return len(names)


# {
#   "責務": "コマンドラインから gate を実行する。",
#   "処理": "verify は配布ディレクトリを、secrets はリポジトリを検査する。",
#   "引数": {"argv": "引数の一覧（省略時は sys.argv）"},
#   "戻り値": "成功は 0、release を止める場合は 1（使い方の誤りは argparse が 2 で終了）"
# }
def main(argv=None):
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)
    verify = commands.add_parser("verify")
    verify.add_argument("dist")
    verify.add_argument("--repo", required=True)
    verify.add_argument("--signer-workflow", required=True)
    commands.add_parser("secrets").add_argument("root")
    args = parser.parse_args(argv)
    try:
        if args.command == "verify":
            names = verify_dist(args.dist, args.repo, args.signer_workflow)
            print(f"release gate: 成功（{', '.join(names)}）")
        else:
            print(f"秘密情報の検査: 成功（{scan_repository(args.root)} ファイル）")
    except (GateError, OSError, UnicodeError) as error:
        print(f"release gate: 失敗: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
