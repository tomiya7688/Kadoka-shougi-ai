#!/usr/bin/env python3
"""Python環境の版と信頼ストアを検査する (Issue #151)。標準ライブラリだけで動く。"""

import argparse
import base64
import hashlib
import json
import os
import platform
import re
import shutil
import ssl
import subprocess
import sys
from importlib import metadata, util

# 下限版。tools/requirements-security.txt と一致させる。
MINIMUMS = {"pip": "26.2.2", "certifi": "2026.10.19", "uv": "0.13.4", "sigstore": "4.5.1"}

# 信頼させない対象の root (SHA-256)。certifi 2026.7.22 に収録された emSign 全4件。
TARGET_ROOTS = {
    "40f6af0346a99aa1cd1d555a4e9cce62c7f9634603ee406615833dc8c8d00367": "emSign Root CA - G1",
    "86a1ecba089c4a8d3bbe2734c612ba341d813e043cf9e8a862cd5c57a36bbe6b": "emSign ECC Root CA - G3",
    "125609aa301da0a249b97a8239cb6a34216f44dcac9f3954b14292f2e8c8608f": "emSign Root CA - C1",
    "bc4d809b15189d78db3e1d8cf4f9726a795da1643ca5f1358e1ddb0edc0d7eb3": "emSign ECC Root CA - C3",
}

# Linux・macOS の OS 信頼ストアの代表的な場所。
SYSTEM_BUNDLES = (
    "/etc/ssl/certs/ca-certificates.crt",
    "/etc/pki/tls/certs/ca-bundle.crt",
    "/etc/ssl/cert.pem",
    "/etc/ssl/ca-bundle.pem",
)

# CA bundle を差し替える環境変数。
BUNDLE_VARIABLES = ("SSL_CERT_FILE", "REQUESTS_CA_BUNDLE", "CURL_CA_BUNDLE", "PIP_CERT")

PEM_PATTERN = re.compile(
    r"-----BEGIN (?:TRUSTED )?CERTIFICATE-----(.*?)-----END (?:TRUSTED )?CERTIFICATE-----", re.S
)


# {
#   "責務": {"is_older": "版が下限より古いかを判定する"},
#   "処理": ["版の数値部分を取り出して桁をそろえる", "下限と比較し、同じ数値の事前リリースは古いと扱う"],
#   "引数": {"version": "確認した版", "minimum": "下限版"},
#   "戻り値": {"older": "古い、または版を解釈できない場合はTrue"}
# }
def is_older(version, minimum):
    found = re.match(r"\s*(\d+(?:\.\d+)*)(.*)", version or "")
    if not found:
        return True
    current = [int(part) for part in found.group(1).split(".")]
    wanted = [int(part) for part in minimum.split(".")]
    width = max(len(current), len(wanted))
    current += [0] * (width - len(current))
    wanted += [0] * (width - len(wanted))
    if current != wanted:
        return current < wanted
    return re.match(r"\.?(a|b|rc|dev)", found.group(2)) is not None


# {
#   "責務": {"split_bundle": "PEM文字列を証明書ごとのDERと指紋に分ける"},
#   "処理": ["証明書ブロックを順に取り出す", "DERへ復号してSHA-256を計算する"],
#   "引数": {"text": "CA bundle の内容"},
#   "戻り値": {"items": "(指紋, PEMブロック) の一覧。TRUSTED形式は後続の信頼属性を指紋に含めない"}
# }
def split_bundle(text):
    items = []
    for block in PEM_PATTERN.finditer(text):
        raw = base64.b64decode("".join(block.group(1).split()))
        items.append((hashlib.sha256(_first_der(raw)).hexdigest(), block.group(0)))
    return items


# {
#   "責務": {"_first_der": "先頭のDER要素だけを切り出す"},
#   "処理": ["ASN.1の長さを読んで先頭要素の終端を求める"],
#   "引数": {"raw": "復号したバイト列"},
#   "戻り値": {"der": "先頭要素。長さ形式でなければ入力のまま"}
# }
def _first_der(raw):
    if len(raw) < 2 or raw[0] != 0x30:
        return raw
    if raw[1] < 0x80:
        return raw[: 2 + raw[1]]
    count = raw[1] & 0x7F
    return raw[: 2 + count + int.from_bytes(raw[2 : 2 + count], "big")]


# {
#   "責務": {"inspect_file": "1つのCA bundleに対象rootが残っているか調べる"},
#   "処理": ["ファイルを読んで証明書を数える", "対象の指紋と照合する"],
#   "引数": {"source": "利用元の名前", "path": "bundle のパス"},
#   "戻り値": {"entry": "利用元・実ファイル・件数・対象root・エラー"}
# }
def inspect_file(source, path):
    entry = {"source": source, "path": os.path.realpath(path), "count": 0, "targets": []}
    try:
        with open(path, encoding="ascii", errors="replace") as stream:
            items = split_bundle(stream.read())
    except (OSError, ValueError) as error:
        entry["error"] = str(error)
        return entry
    entry["count"] = len(items)
    entry["targets"] = sorted({TARGET_ROOTS[key] for key, _ in items if key in TARGET_ROOTS})
    if not items:
        entry["error"] = "証明書がありません"
    return entry


# {
#   "責務": {"collect_bundles": "この実行環境が参照しうるCA bundleと信頼ストアを集めて調べる"},
#   "処理": ["certifiとpip同梱certifiを調べる", "環境変数の指定先を調べる", "OpenSSLの既定とOSのストアを調べる"],
#   "引数": {},
#   "戻り値": {"bundles": "inspect_file の結果の一覧"}
# }
def collect_bundles():
    bundles = []
    if util.find_spec("certifi"):
        import certifi

        bundles.append(inspect_file("certifi.where()", certifi.where()))
    pip_spec = util.find_spec("pip")
    if pip_spec and pip_spec.origin:
        vendored = os.path.join(os.path.dirname(pip_spec.origin), "_vendor", "certifi", "cacert.pem")
        if os.path.exists(vendored):
            bundles.append(inspect_file("pip同梱certifi", vendored))
    for name in BUNDLE_VARIABLES:
        if os.environ.get(name):
            bundles.append(inspect_file("環境変数" + name, os.environ[name]))
    defaults = ssl.get_default_verify_paths()
    if defaults.cafile:
        bundles.append(inspect_file("ssl既定cafile", defaults.cafile))
    # capath は1証明書1ファイル。対象rootを含むファイルと読めないファイルだけを記録する。
    if defaults.capath and os.path.isdir(defaults.capath):
        for name in sorted(os.listdir(defaults.capath)):
            path = os.path.join(defaults.capath, name)
            if os.path.isfile(path):
                entry = inspect_file("ssl既定capath", path)
                if entry["targets"]:
                    bundles.append(entry)
    for path in SYSTEM_BUNDLES:
        if os.path.isfile(path):
            entry = inspect_file("OS信頼ストア", path)
            if entry not in bundles:
                bundles.append(entry)
    if hasattr(ssl, "enum_certificates"):
        keys = [hashlib.sha256(item[0]).hexdigest() for item in ssl.enum_certificates("ROOT")]
        targets = sorted({TARGET_ROOTS[key] for key in keys if key in TARGET_ROOTS})
        bundles.append(
            {"source": "Windows ROOTストア", "path": "ROOT", "count": len(keys), "targets": targets}
        )
    return bundles


# {
#   "責務": {"collect_versions": "Pythonと関連ツールの版を集める"},
#   "処理": ["導入済みパッケージの版を読む", "PATH上のuvがあれば版を実行して読む"],
#   "引数": {},
#   "戻り値": {"versions": "名前と版。未導入はNone"}
# }
def collect_versions():
    versions = {"python": platform.python_version()}
    for name in ("pip", "certifi", "sigstore"):
        try:
            versions[name] = metadata.version(name)
        except metadata.PackageNotFoundError:
            versions[name] = None
    versions["uv"] = None
    uv_path = shutil.which("uv")
    if uv_path:
        result = subprocess.run([uv_path, "--version"], capture_output=True, text=True, check=False)
        words = result.stdout.split()
        versions["uv"] = words[1] if result.returncode == 0 and len(words) > 1 else "不明"
    return versions


# {
#   "責務": {"uv_trust_source": "uvが使う信頼元を環境変数から判定する"},
#   "処理": ["OSのストアを使う指定があるか調べる"],
#   "引数": {"environment": "環境変数の対応表"},
#   "戻り値": {"source": "systemはOSのストア、bundledはuv同梱のroot"}
# }
def uv_trust_source(environment):
    for name in ("UV_SYSTEM_CERTS", "UV_NATIVE_TLS"):
        if environment.get(name, "").lower() in ("1", "true", "yes", "on"):
            return "system"
    return "bundled"


# {
#   "責務": {"collect_report": "現在のPython環境の確認結果を作る"},
#   "処理": ["実行ファイル・版・CA bundle・uvの信頼元をまとめる"],
#   "引数": {},
#   "戻り値": {"report": "1環境分の確認結果"}
# }
def collect_report():
    versions = collect_versions()
    return {
        "executable": sys.executable,
        "versions": versions,
        "uv_trust_source": uv_trust_source(os.environ) if versions["uv"] else None,
        "bundles": collect_bundles(),
    }


# {
#   "責務": {"find_violations": "確認結果から完了条件に反する項目を挙げる"},
#   "処理": ["導入済みの版が下限以上か調べる", "版だけの指定でなければuvの信頼元と全bundleの対象rootと読取り失敗を調べる"],
#   "引数": {"report": "1環境分の確認結果", "versions_only": "版の検査だけにする指定", "required": "導入必須の名前"},
#   "戻り値": {"violations": "違反の説明の一覧。空なら合格"}
# }
def find_violations(report, versions_only=False, required=()):
    violations = []
    for name, minimum in MINIMUMS.items():
        version = report["versions"].get(name)
        if version is None:
            if name in required:
                violations.append(f"{name} が未導入です")
        elif is_older(version, minimum):
            violations.append(f"{name} {version} は下限 {minimum} より古い版です")
    if versions_only:
        return violations
    # uv同梱のrootは中身を検査できないため合格にしない。
    if report.get("uv_trust_source") == "bundled":
        violations.append("uv が同梱rootを使っています (UV_SYSTEM_CERTS=1 でOSのストアにしてください)")
    # 何も調べられなかった場合は合格にしない。
    if not report["bundles"]:
        violations.append("CA bundle / 信頼ストアを1つも確認できません")
    for entry in report["bundles"]:
        if entry.get("error"):
            violations.append(f"{entry['source']} {entry['path']}: {entry['error']}")
        if entry["targets"]:
            names = ", ".join(entry["targets"])
            violations.append(f"{entry['source']} {entry['path']} が {names} を信頼しています")
    return violations


# {
#   "責務": {"find_venvs": "ディレクトリ配下の仮想環境のPythonを探す (#151)"},
#   "処理": ["pyvenv.cfg を持つディレクトリを探す", "OSごとの実行ファイルの場所を返す"],
#   "引数": {"root": "探索の起点"},
#   "戻り値": {"interpreters": "実行ファイルの一覧。見つからない環境は想定の場所を返して失敗させる"}
# }
def find_venvs(root):
    interpreters = []
    for directory, names, files in os.walk(root):
        if "pyvenv.cfg" not in files:
            continue
        names.clear()
        windows = os.path.join(directory, "Scripts", "python.exe")
        posix = os.path.join(directory, "bin", "python")
        interpreters.append(windows if os.path.exists(windows) else posix)
    return sorted(interpreters)


# {
#   "責務": {"report_for": "別のPythonで同じ確認を実行して結果を受け取る"},
#   "処理": ["対象のPythonにこのスクリプトを実行させる", "JSONを読み取る"],
#   "引数": {"interpreter": "対象の実行ファイル"},
#   "戻り値": {"report": "確認結果。実行できない場合はerrorを持つ"}
# }
def report_for(interpreter):
    try:
        result = subprocess.run(
            [interpreter, os.path.abspath(__file__), "--collect"],
            capture_output=True,
            text=True,
            check=True,
            timeout=300,
        )
        return json.loads(result.stdout)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        return {"executable": interpreter, "error": str(error)}


# {
#   "責務": {"write_filtered_bundle": "対象rootを除いたCA bundleを新しいファイルに書く"},
#   "処理": ["元のbundleを分割する", "対象の指紋を除いて書き出す", "元のファイルは変更しない"],
#   "引数": {"source": "元のbundle", "destination": "出力先"},
#   "戻り値": {"removed": "除いた証明書の件数"}
# }
def write_filtered_bundle(source, destination):
    if os.path.realpath(source) == os.path.realpath(destination):
        raise ValueError("出力先は元のファイルと別にしてください")
    with open(source, encoding="ascii", errors="replace") as stream:
        items = split_bundle(stream.read())
    kept = [pem for key, pem in items if key not in TARGET_ROOTS]
    if not kept:
        raise ValueError("残る証明書がありません")
    with open(destination, "w", encoding="ascii", newline="\n") as stream:
        stream.write("\n".join(kept) + "\n")
    return len(items) - len(kept)


# {
#   "責務": {"main": "引数に応じて確認・収集・除外bundle作成を実行する"},
#   "処理": ["引数を解析する", "対象環境の結果と違反をJSONで出力する"],
#   "引数": {"argv": "コマンドライン引数。Noneならsys.argv"},
#   "戻り値": {"code": "0は合格、1は違反あり、2は実行できない入力"}
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--python", action="append", default=[], help="確認するPython (複数可)")
    parser.add_argument("--scan", action="append", default=[], help="venvを探すディレクトリ")
    parser.add_argument("--versions-only", action="store_true", help="版だけを判定する")
    parser.add_argument("--require", action="append", default=[], choices=sorted(MINIMUMS))
    parser.add_argument("--write-filtered-bundle", nargs=2, metavar=("SOURCE", "DEST"))
    parser.add_argument("--collect", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.collect:
        print(json.dumps(collect_report()))
        return 0
    if args.write_filtered_bundle:
        try:
            removed = write_filtered_bundle(*args.write_filtered_bundle)
        except (OSError, ValueError) as error:
            print(f"error: {error}", file=sys.stderr)
            return 2
        print(f"removed={removed}")
        return 0
    for root in args.scan:
        if not os.path.isdir(root):
            print(f"error: ディレクトリがありません: {root}", file=sys.stderr)
            return 2
    targets = args.python + [path for root in args.scan for path in find_venvs(root)]
    reports = [collect_report()] + [report_for(path) for path in targets]
    failed = False
    for report in reports:
        if "error" in report:
            report["violations"] = ["確認を実行できません: " + report["error"]]
        else:
            report["violations"] = find_violations(report, args.versions_only, args.require)
        failed = failed or bool(report["violations"])
    print(json.dumps({"environments": reports}, ensure_ascii=False, indent=2))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
