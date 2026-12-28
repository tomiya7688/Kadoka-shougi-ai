#!/usr/bin/env python3
"""release gate の合格と拒否を確かめる試験（Issue #152）。"""

import hashlib
import io
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "release_gate"))
import release_gate  # noqa: E402

ARCHIVE = "KadokaShougiAI-linux-x86_64.tar.gz"
# この試験ファイル自体が秘密鍵と判定されないよう、見出しは分けて組み立てる。
FAKE_KEY = b"-----BEGIN " + b"PRIVATE KEY-----\nnot-a-key\n"


# {
#   "責務": "試験用の tar.gz を作る。",
#   "処理": "1件のファイルを持つ gzip 圧縮の tar を書く。",
#   "引数": {"path": "出力先", "name": "中のファイル名", "data": "中の内容"}
# }
def write_archive(path, name, data):
    with tarfile.open(path, "w:gz") as archive:
        info = tarfile.TarInfo(name)
        info.size = len(data)
        archive.addfile(info, io.BytesIO(data))


# {
#   "責務": "verify_dist と scan_repository の判定を確かめる。",
#   "処理": "一時ディレクトリに配布一式を作り、gh の実行は差し替える。",
#   "フィールド": {"dist": "配布ディレクトリ", "commands": "実行しようとした gh コマンド"}
# }
class ReleaseGateTest(unittest.TestCase):
    # {
    #   "責務": "合格する配布一式を用意する。",
    #   "処理": "archive と VERIFY.md を作り、SHA256SUMS を書く。"
    # }
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.dist = Path(temporary.name)
        self.commands = []
        write_archive(self.dist / ARCHIVE, "bin/kadoka_shogi", b"binary")
        (self.dist / "VERIFY.md").write_bytes(b"verify")
        self.write_manifest([ARCHIVE, "VERIFY.md"])

    # {
    #   "責務": "指定したファイルの SHA256SUMS を書く。",
    #   "処理": "sha256sum と同じ形式で出力する。",
    #   "引数": {"names": "載せるファイル名"}
    # }
    def write_manifest(self, names):
        lines = [f"{hashlib.sha256((self.dist / n).read_bytes()).hexdigest()}  {n}\n" for n in names]
        (self.dist / "SHA256SUMS").write_text("".join(lines), encoding="utf-8")

    # {
    #   "責務": "gh を差し替えて gate を実行する。",
    #   "処理": "コマンドを記録し、指定したファイルの検証だけを失敗させる。",
    #   "引数": {"failing": "検証に失敗させるファイル名"},
    #   "戻り値": "verify_dist の戻り値"
    # }
    def verify(self, failing=None):
        def run(command):
            self.commands.append(command)
            return subprocess.CompletedProcess(command, int(Path(command[3]).name == failing))

        return release_gate.verify_dist(self.dist, "o/r", "o/r/.github/workflows/w.yml", run)

    # {"責務": "全ファイルが署名 workflow を指定して検証されることを確かめる。"}
    def test_accepts_complete_distribution(self):
        self.assertEqual(self.verify(), [ARCHIVE, "VERIFY.md", "SHA256SUMS"])
        self.assertEqual(len(self.commands), 3)
        self.assertTrue(all("--signer-workflow" in c for c in self.commands))

    # {"責務": "どのファイルの attestation 失敗でも止まることを確かめる。"}
    def test_rejects_failed_attestation(self):
        for name in (ARCHIVE, "VERIFY.md", "SHA256SUMS"):
            with self.assertRaises(release_gate.GateError):
                self.verify(failing=name)

    # {"責務": "内容の改変を拒否することを確かめる。"}
    def test_rejects_checksum_mismatch(self):
        (self.dist / "VERIFY.md").write_bytes(b"changed")
        with self.assertRaises(release_gate.GateError):
            self.verify()

    # {"責務": "manifest に無いファイルと、manifest にだけある名前を拒否することを確かめる。"}
    def test_rejects_unlisted_or_missing_file(self):
        (self.dist / "extra.tar.gz").write_bytes(b"x")
        with self.assertRaises(release_gate.GateError):
            self.verify()
        (self.dist / "extra.tar.gz").unlink()
        (self.dist / "VERIFY.md").unlink()
        with self.assertRaises(release_gate.GateError):
            self.verify()

    # {"責務": "検証方式の無い種類（Windows の実行ファイルなど）を拒否することを確かめる。"}
    def test_rejects_unsupported_artifact(self):
        (self.dist / "setup.exe").write_bytes(b"MZ")
        self.write_manifest([ARCHIVE, "VERIFY.md", "setup.exe"])
        with self.assertRaises(release_gate.GateError):
            self.verify()
        self.assertEqual(self.commands, [])

    # {"責務": "manifest が無い、または形式が不正な場合に拒否することを確かめる。"}
    def test_rejects_bad_manifest(self):
        for text in ("broken\n", "0" * 64 + "  ../x\n", ""):
            (self.dist / "SHA256SUMS").write_text(text, encoding="utf-8")
            with self.assertRaises(release_gate.GateError):
                self.verify()
        (self.dist / "SHA256SUMS").unlink()
        with self.assertRaises(release_gate.GateError):
            self.verify()

    # {"責務": "archive に秘密鍵が入っている場合に拒否することを確かめる。"}
    def test_rejects_secret_in_archive(self):
        write_archive(self.dist / ARCHIVE, "share/id.pem", FAKE_KEY)
        self.write_manifest([ARCHIVE, "VERIFY.md"])
        with self.assertRaises(release_gate.GateError):
            self.verify()

    # {"責務": "追跡中の鍵ストアと秘密鍵を検出することを確かめる。"}
    def test_scans_tracked_secrets(self):
        subprocess.run(["git", "init", "-q", str(self.dist)], check=True)
        subprocess.run(["git", "-C", str(self.dist), "add", "VERIFY.md"], check=True)
        self.assertEqual(release_gate.scan_repository(self.dist), 1)
        for name, data in (("release.pfx", b"x"), ("notes.txt", FAKE_KEY)):
            (self.dist / name).write_bytes(data)
            subprocess.run(["git", "-C", str(self.dist), "add", name], check=True)
            with self.assertRaises(release_gate.GateError):
                release_gate.scan_repository(self.dist)
            subprocess.run(["git", "-C", str(self.dist), "rm", "-q", "--cached", name], check=True)


if __name__ == "__main__":
    unittest.main()
