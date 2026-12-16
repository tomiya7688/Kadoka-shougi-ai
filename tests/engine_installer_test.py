"""エンジン取得インストーラ v1 の検査（偽の HTTP サーバーのみを使う。実サイトには接続しない）。"""

from __future__ import annotations

import contextlib
import hashlib
import http.server
import io
import json
import sys
import tempfile
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "engine_installer"))

import install_engines as ie  # noqa: E402


# {
#   "責務": {"_FakeHandler": "テスト用の asset を配る HTTP ハンドラ"},
#   "処理": ["要求パスを routes から探す", "リダイレクトまたは本文を返す", "User-Agent と要求回数を記録する"],
#   "補足": ["routes は server 属性（パス→bytes、または ('redirect', 先URL)）"]
# }
class _FakeHandler(http.server.BaseHTTPRequestHandler):
    # {
    #   "責務": {"log_message": "標準エラーへの要求ログを抑止する"},
    #   "引数": {"format": "ログ書式", "args": "ログ値"},
    #   "戻り値": {"None": "何も出力しない"}
    # }
    def log_message(self, format, *args):  # noqa: A002
        return

    # {
    #   "責務": {"do_GET": "routes に従って応答する"},
    #   "処理": ["要求パスと User-Agent を記録する", "未登録なら 404 を返す", "リダイレクトか本文を返す"],
    #   "戻り値": {"None": "応答を書き出す"}
    # }
    def do_GET(self):
        self.server.hits.append(self.path)
        self.server.agents.append(self.headers.get("User-Agent"))
        route = self.server.routes.get(self.path)
        if route is None:
            self.send_error(404)
            return
        if isinstance(route, tuple):
            self.send_response(302)
            self.send_header("Location", route[1])
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(route)))
        self.end_headers()
        self.wfile.write(route)


# {
#   "責務": {"FakeAssetTestCase": "偽の asset サーバーと一時ディレクトリを用意する基底テストクラス"},
#   "フィールド": {"base": "偽サーバーの基点 URL（末尾は /）", "server": "ThreadingHTTPServer"},
#   "処理": ["setUp で偽サーバーを起動する", "tearDown で停止し一時ディレクトリを消す"]
# }
class FakeAssetTestCase(unittest.TestCase):
    # {
    #   "責務": {"setUp": "偽サーバーと一時ディレクトリを起動する"},
    #   "処理": ["127.0.0.1 の空きポートで起動する", "一時ディレクトリを作る"],
    #   "副作用": {"サーバー": "スレッドで待ち受けを開始する"}
    # }
    def setUp(self):
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), _FakeHandler)
        self.server.routes = {}
        self.server.hits = []
        self.server.agents = []
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base = f"http://127.0.0.1:{self.server.server_address[1]}/"
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    # {
    #   "責務": {"tearDown": "偽サーバーを止め、一時ディレクトリを消す"},
    #   "副作用": {"サーバー": "停止する", "一時ディレクトリ": "削除する"}
    # }
    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.tmp.cleanup()

    # {
    #   "責務": {"make_engines": "偽 asset を指すエンジン一覧を作る"},
    #   "処理": ["各ファイルの sha256 と size を計算する", "マニフェストと同じ構造にする"],
    #   "引数": {"files": "url 名からバイト列への辞書", "sha_override": "install_path 名から差し替える sha256 の辞書"},
    #   "戻り値": {"engines": "検証済みに通るエンジン辞書の配列"}
    # }
    def make_engines(self, files, sha_override=None):
        sha_override = sha_override or {}
        items = []
        for name, data in files.items():
            digest = hashlib.sha256(data).hexdigest()
            items.append(
                {
                    "url": name,
                    "install_path": f"eval/{name}",
                    "sha256": sha_override.get(name, digest),
                    "size": len(data),
                }
            )
        return [
            {
                "id": "fake-engine",
                "name": "Fake Engine",
                "author": "test",
                "description": "テスト用の偽エンジン",
                "license": {"engine_spdx": "GPL-3.0", "evaluation_spdx": "MIT"},
                "fetch_verified": False,
                "asset_base_url": self.base + "asset/",
                "files": items,
            }
        ]

    # {
    #   "責務": {"serve": "偽 asset を routes に登録する"},
    #   "引数": {"files": "url 名からバイト列への辞書"},
    #   "戻り値": {"None": "登録だけを行う"}
    # }
    def serve(self, files):
        for name, data in files.items():
            self.server.routes[f"/asset/{name}"] = data


# {
#   "責務": {"ManifestTest": "マニフェストの読込と検証を確かめる"},
#   "処理": ["実マニフェストを読んで構造を確かめる", "不正な値が拒否されることを確かめる"]
# }
class ManifestTest(unittest.TestCase):
    # {
    #   "責務": {"test_real_manifest_is_valid": "同梱マニフェストが検証を通り、取得確認の内容が正しいことを確かめる"},
    #   "処理": ["load_manifest で読む", "id の集合と取得確認済みの集合を比べる", "sha256 の形式を確かめる"]
    # }
    def test_real_manifest_is_valid(self):
        engines = ie.load_manifest(ie.DEFAULT_MANIFEST)
        ids = {entry["id"] for entry in engines}
        self.assertEqual(
            ids,
            {"tsuyouraou-11micro", "tsuyouraou-11mini", "aobannue", "yaneuraou-hao", "kp256-1sec"},
        )
        verified = {entry["id"] for entry in engines if entry["fetch_verified"]}
        self.assertEqual(verified, {"tsuyouraou-11micro", "tsuyouraou-11mini", "aobannue"})
        for entry in engines:
            for item in entry["files"]:
                self.assertRegex(item["sha256"], r"^[0-9a-f]{64}$")

    # {
    #   "責務": {"test_duplicate_id_is_rejected": "同じ id のエンジンを拒否することを確かめる"},
    #   "処理": ["同じ id を2件含むデータを検証する"],
    #   "エラー": {"ManifestError": "重複を検出して例外にする（テストの期待）"}
    # }
    def test_duplicate_id_is_rejected(self):
        entry = json.loads(json.dumps(ie.load_manifest(ie.DEFAULT_MANIFEST)[0]))
        with self.assertRaises(ie.ManifestError):
            ie.validate_manifest({"engines": [entry, entry]})

    # {
    #   "責務": {"test_bad_sha_and_unsafe_path_are_rejected": "不正な sha256 と危険な配置先を拒否することを確かめる"},
    #   "処理": ["sha256 が短い場合を検証する", "../ を含む install_path を検証する"]
    # }
    def test_bad_sha_and_unsafe_path_are_rejected(self):
        entry = json.loads(json.dumps(ie.load_manifest(ie.DEFAULT_MANIFEST)[0]))
        bad_sha = json.loads(json.dumps(entry))
        bad_sha["files"][0]["sha256"] = "abc"
        with self.assertRaises(ie.ManifestError):
            ie.validate_manifest({"engines": [bad_sha]})
        bad_path = json.loads(json.dumps(entry))
        bad_path["files"][0]["install_path"] = "../escape.bin"
        with self.assertRaises(ie.ManifestError):
            ie.validate_manifest({"engines": [bad_path]})

    # {
    #   "責務": {"test_source_and_build_are_checked": "任意項目 source と build の正しい例を通し、不正な commit と空の edition を拒否することを確かめる"},
    #   "処理": ["同梱の2件目に source と build があるか確かめる", "commit が40桁でない場合を検証する", "build.edition が空の場合を検証する"],
    #   "エラー": {"ManifestError": "不正な値を検出して例外にする（テストの期待）"}
    # }
    def test_source_and_build_are_checked(self):
        real = ie.load_manifest(ie.DEFAULT_MANIFEST)
        entry = json.loads(json.dumps(real[0]))
        self.assertEqual(entry["source"]["commit"], "c1b80eaa09fe13d5f12b1599d1ae4d53c224de30")
        self.assertEqual(entry["build"]["target"], "normal")
        self.assertEqual(entry["build"]["target_cpu"], "AVX2")
        ie.validate_manifest({"engines": [entry]})
        short_commit = json.loads(json.dumps(entry))
        short_commit["source"]["commit"] = "c1b80eaa"
        with self.assertRaises(ie.ManifestError):
            ie.validate_manifest({"engines": [short_commit]})
        empty_edition = json.loads(json.dumps(entry))
        empty_edition["build"]["edition"] = ""
        with self.assertRaises(ie.ManifestError):
            ie.validate_manifest({"engines": [empty_edition]})


# {
#   "責務": {"InstallTest": "install の拒否・検証・配置・再利用を確かめる"},
#   "処理": ["ライセンス未同意、sha256 不一致、成功配置、既存ファイルの再利用を確かめる"]
# }
class InstallTest(FakeAssetTestCase):
    # {
    #   "責務": {"test_install_without_license_is_refused": "同意なしの install が終了コード2で拒否されることを確かめる"},
    #   "処理": ["偽マニフェストを一時ファイルに書く", "--accept-license 無しで main を呼ぶ", "配置物が無いことを確かめる"]
    # }
    def test_install_without_license_is_refused(self):
        payload = b"weights"
        self.serve({"nn.bin": payload})
        manifest = self.root / "manifest.json"
        manifest.write_text(json.dumps({"engines": self.make_engines({"nn.bin": payload})}), encoding="utf-8")
        dest = self.root / "dest"
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            code = ie.main(["install", "fake-engine", "--dest", str(dest), "--manifest", str(manifest)])
        self.assertEqual(code, 2)
        self.assertEqual(self.server.hits, [])
        self.assertFalse((dest / "fake-engine").exists())

    # {
    #   "責務": {"test_license_refusal_in_api": "install_engine が同意なしで例外にすることを確かめる"},
    #   "処理": ["accept_license=False で呼ぶ", "LicenseNotAccepted を確かめる"],
    #   "エラー": {"LicenseNotAccepted": "テストの期待する例外"}
    # }
    def test_license_refusal_in_api(self):
        engines = self.make_engines({"nn.bin": b"x"})
        with contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ie.LicenseNotAccepted):
                ie.install_engine(engines, "fake-engine", self.root / "dest", False, ("http",))

    # {
    #   "責務": {"test_sha_mismatch_leaves_nothing": "sha256 が違うと失敗し、成果物が残らないことを確かめる"},
    #   "処理": ["2ファイルのうち2件目の sha256 を誤らせる", "InstallerError を確かめる", "dest に通常ファイルが無いことを確かめる"],
    #   "エラー": {"InstallerError": "テストの期待する例外"}
    # }
    def test_sha_mismatch_leaves_nothing(self):
        files = {"nn.bin": b"first-file", "progress.bin": b"second-file"}
        self.serve(files)
        engines = self.make_engines(files, sha_override={"progress.bin": "0" * 64})
        dest = self.root / "dest"
        with contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ie.InstallerError):
                ie.install_engine(engines, "fake-engine", dest, True, ("http",))
        leftovers = [p for p in dest.rglob("*") if p.is_file()] if dest.exists() else []
        self.assertEqual(leftovers, [])
        self.assertFalse((dest / "fake-engine").exists())

    # {
    #   "責務": {"test_successful_install_writes_files_and_record": "正しい sha256 なら配置され installed.json が書かれることを確かめる"},
    #   "処理": ["install_engine を実行する", "配置内容と installed.json の内容を確かめる", "User-Agent を確かめる"]
    # }
    def test_successful_install_writes_files_and_record(self):
        files = {"nn.bin": b"network-bytes"}
        self.serve(files)
        engines = self.make_engines(files)
        dest = self.root / "dest"
        with contextlib.redirect_stdout(io.StringIO()):
            target = ie.install_engine(engines, "fake-engine", dest, True, ("http",))
        self.assertEqual((target / "eval" / "nn.bin").read_bytes(), b"network-bytes")
        record = json.loads((target / "installed.json").read_text(encoding="utf-8"))
        self.assertEqual(record["id"], "fake-engine")
        self.assertEqual(record["files"][0]["sha256"], hashlib.sha256(b"network-bytes").hexdigest())
        self.assertEqual(record["license"]["engine_spdx"], "GPL-3.0")
        self.assertIn("installed_at", record)
        self.assertEqual(set(self.server.agents), {ie.USER_AGENT})

    # {
    #   "責務": {"test_existing_identical_file_is_not_fetched": "同じ sha256 の既存ファイルを再取得しないことを確かめる"},
    #   "処理": ["1回目の install で配置する", "2回目で要求回数を数える", "nn.bin への要求が増えないことを確かめる"]
    # }
    def test_existing_identical_file_is_not_fetched(self):
        files = {"nn.bin": b"reuse-me"}
        self.serve(files)
        engines = self.make_engines(files)
        dest = self.root / "dest"
        with contextlib.redirect_stdout(io.StringIO()):
            ie.install_engine(engines, "fake-engine", dest, True, ("http",))
            self.server.hits.clear()
            ie.install_engine(engines, "fake-engine", dest, True, ("http",))
        self.assertEqual(self.server.hits, [])
        self.assertEqual((dest / "fake-engine" / "eval" / "nn.bin").read_bytes(), b"reuse-me")

    # {
    #   "責務": {"test_default_scheme_refuses_http": "既定の https 限定により http の取得先を拒否することを確かめる"},
    #   "処理": ["既定のスキームで install_engine を呼ぶ", "要求が出ないことを確かめる"],
    #   "エラー": {"InstallerError": "テストの期待する例外"}
    # }
    def test_default_scheme_refuses_http(self):
        files = {"nn.bin": b"plain"}
        self.serve(files)
        engines = self.make_engines(files)
        with contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ie.InstallerError):
                ie.install_engine(engines, "fake-engine", self.root / "dest", True)
        self.assertEqual(self.server.hits, [])

    # {
    #   "責務": {"test_redirect_to_disallowed_scheme_is_refused": "許可されないスキームへのリダイレクトを拒否することを確かめる"},
    #   "処理": ["ftp へ転送する応答を routes に置く", "install_engine を実行する", "InstallerError を確かめる"],
    #   "エラー": {"InstallerError": "テストの期待する例外"}
    # }
    def test_redirect_to_disallowed_scheme_is_refused(self):
        self.server.routes["/asset/nn.bin"] = ("redirect", "ftp://127.0.0.1:1/nn.bin")
        engines = self.make_engines({"nn.bin": b"unused"})
        with contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ie.InstallerError):
                ie.install_engine(engines, "fake-engine", self.root / "dest", True, ("http",))


if __name__ == "__main__":
    unittest.main()
