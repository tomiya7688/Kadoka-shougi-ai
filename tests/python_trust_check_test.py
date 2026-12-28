"""python_trust_check の単体試験 (Issue #151)。ネットワークと実環境の信頼ストアに依存しない。"""

import base64
import contextlib
import hashlib
import importlib.util
import io
import os
import sys
import tempfile
import unittest
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCRIPT = os.path.join(ROOT, "tools", "python_trust_check", "script", "python_trust_check.py")
SPEC = importlib.util.spec_from_file_location("python_trust_check", SCRIPT)
CHECK = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CHECK)

# 長さ3のDER SEQUENCEを証明書の代用にする。
GOOD_DER = b"\x30\x03\x02\x01\x01"
BAD_DER = b"\x30\x03\x02\x01\x02"
BAD_KEY = hashlib.sha256(BAD_DER).hexdigest()


# {
#   "責務": {"pem": "試験用のPEMブロックを作る"},
#   "処理": ["DERをbase64にして囲む"],
#   "引数": {"der": "内容", "label": "PEMの種類"},
#   "戻り値": {"text": "PEM文字列"}
# }
def pem(der, label="CERTIFICATE"):
    body = base64.b64encode(der).decode()
    return f"-----BEGIN {label}-----\n{body}\n-----END {label}-----\n"


# {
#   "責務": {"PythonTrustCheckTest": "版の判定・bundleの照合・除外・終了コードを確かめる"},
#   "フィールド": {"directory": "試験ごとの一時ディレクトリ"}
# }
class PythonTrustCheckTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリと試験用の対象rootを用意する"},
    #   "処理": ["一時ディレクトリを作る", "対象rootを試験用の指紋に差し替える"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = temporary.name
        patcher = mock.patch.dict(CHECK.TARGET_ROOTS, {BAD_KEY: "test root"})
        patcher.start()
        self.addCleanup(patcher.stop)

    # {
    #   "責務": {"write": "一時ファイルを作る"},
    #   "処理": ["文字列を書き込む"],
    #   "引数": {"name": "ファイル名", "text": "内容"},
    #   "戻り値": {"path": "作成したパス"}
    # }
    def write(self, name, text):
        path = os.path.join(self.directory, name)
        with open(path, "w", encoding="ascii") as stream:
            stream.write(text)
        return path

    # {
    #   "責務": {"test_version_comparison": "下限との比較を確かめる"},
    #   "処理": ["同値・古い版・新しい版・事前リリース・不明を比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_version_comparison(self):
        self.assertFalse(CHECK.is_older("26.2.2", "26.2.2"))
        self.assertFalse(CHECK.is_older("26.3", "26.2.2"))
        self.assertFalse(CHECK.is_older("2026.10.19.post1", "2026.10.19"))
        self.assertTrue(CHECK.is_older("26.2", "26.2.2"))
        self.assertTrue(CHECK.is_older("26.2.2rc1", "26.2.2"))
        self.assertTrue(CHECK.is_older("不明", "0.13.4"))

    # {
    #   "責務": {"test_target_root_is_reported": "対象rootの残存を違反にする"},
    #   "処理": ["通常形式とTRUSTED形式を照合する", "版だけの判定では違反にしない"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_target_root_is_reported(self):
        trusted = pem(BAD_DER + b"\x30\x00", "TRUSTED CERTIFICATE")
        for text in (pem(GOOD_DER) + pem(BAD_DER), trusted):
            entry = CHECK.inspect_file("test", self.write("bundle.pem", text))
            self.assertEqual(entry["targets"], ["test root"])
        report = {"versions": {"pip": "26.3"}, "bundles": [entry]}
        self.assertEqual(len(CHECK.find_violations(report)), 1)
        self.assertEqual(CHECK.find_violations(report, versions_only=True), [])

    # {
    #   "責務": {"test_uv_trust_source": "uv同梱rootの利用を違反にする"},
    #   "処理": ["環境変数ごとの信頼元を調べる", "同梱rootの違反を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_uv_trust_source(self):
        self.assertEqual(CHECK.uv_trust_source({}), "bundled")
        self.assertEqual(CHECK.uv_trust_source({"UV_NATIVE_TLS": "true"}), "system")
        self.assertEqual(CHECK.uv_trust_source({"UV_SYSTEM_CERTS": "0"}), "bundled")
        entry = CHECK.inspect_file("test", self.write("good.pem", pem(GOOD_DER)))
        report = {"versions": {}, "uv_trust_source": "bundled", "bundles": [entry]}
        self.assertEqual(len(CHECK.find_violations(report)), 1)

    # {
    #   "責務": {"test_uninspectable_is_not_success": "確認できない状態を合格にしない"},
    #   "処理": ["欠損ファイル・空ファイル・bundleなし・必須の未導入を調べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_uninspectable_is_not_success(self):
        for path in (os.path.join(self.directory, "none.pem"), self.write("empty.pem", "")):
            self.assertIn("error", CHECK.inspect_file("test", path))
        self.assertTrue(CHECK.find_violations({"versions": {}, "bundles": []}))
        report = {"versions": {"certifi": None}, "bundles": []}
        self.assertEqual(CHECK.find_violations(report, True), [])
        self.assertTrue(CHECK.find_violations(report, True, ["certifi"]))

    # {
    #   "責務": {"test_filtered_bundle": "除外bundleが対象rootだけを除くことを確かめる"},
    #   "処理": ["除外して照合する", "元と同じ出力先を拒否する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_filtered_bundle(self):
        source = self.write("source.pem", pem(GOOD_DER) + pem(BAD_DER))
        destination = os.path.join(self.directory, "filtered.pem")
        self.assertEqual(CHECK.write_filtered_bundle(source, destination), 1)
        entry = CHECK.inspect_file("test", destination)
        self.assertEqual((entry["count"], entry["targets"]), (1, []))
        with self.assertRaises(ValueError):
            CHECK.write_filtered_bundle(source, source)

    # {
    #   "責務": {"test_scan_and_exit_code": "venvの探索と別Pythonの確認失敗を終了コードに反映する"},
    #   "処理": ["実行ファイルの無いvenvを作る", "終了コード1を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_scan_and_exit_code(self):
        self.write("pyvenv.cfg", "")
        self.assertEqual(len(CHECK.find_venvs(self.directory)), 1)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            code = CHECK.main(["--versions-only", "--scan", self.directory])
        self.assertEqual(code, 1)
        self.assertIn("確認を実行できません", output.getvalue())

    # {
    #   "責務": {"test_other_interpreter_is_collected": "指定したPythonの結果を受け取れることを確かめる"},
    #   "処理": ["現在のPythonを対象に指定して収集する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_other_interpreter_is_collected(self):
        report = CHECK.report_for(sys.executable)
        self.assertNotIn("error", report)
        self.assertTrue(report["versions"]["python"])

    # {
    #   "責務": {"test_minimums_match_requirements": "CIの下限指定と検査の下限の一致を確かめる"},
    #   "処理": ["requirements-security.txtを読んで比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_minimums_match_requirements(self):
        path = os.path.join(ROOT, "tools", "requirements-security.txt")
        with open(path, encoding="utf-8") as stream:
            pins = dict(line.strip().split(">=") for line in stream if ">=" in line)
        self.assertEqual(pins, {name: CHECK.MINIMUMS[name] for name in ("pip", "certifi")})


if __name__ == "__main__":
    unittest.main()
