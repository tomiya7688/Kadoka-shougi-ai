"""Linux 配布成果物の workflow（#152）の回帰検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
WORKFLOW = REPO / ".github" / "workflows" / "release-artifacts.yml"
ARCHIVE = "dist/KadokaShougiAI-linux-x86_64.tar.gz"
MANIFEST = "dist/SHA256SUMS"


# {
#   "責務": {"ReleaseArtifactsWorkflowTest": "Linux 配布 workflow が checksum と attestation の必須手順を保つことを確かめる"},
#   "処理": ["workflow の本文を読む", "checksum の作成と自己検証を確かめる", "attestation の対象と CI 内検証を確かめる", "権限と公開の禁止を確かめる"],
#   "補足": ["YAML を解析せず、必須の文字列で検査する。GitHub Release への公開は行わないことを確かめる"]
# }
class ReleaseArtifactsWorkflowTest(unittest.TestCase):
    # {
    #   "責務": {"_text": "workflow の本文を 1 回読む"},
    #   "処理": ["UTF-8 で読み込む"],
    #   "戻り値": "workflow の文字列",
    #   "補足": ["ファイルが無い場合は FileNotFoundError を上げる"]
    # }
    @classmethod
    def setUpClass(cls) -> None:
        cls.text = WORKFLOW.read_text(encoding="utf-8")

    # {
    #   "責務": {"test_checksum_is_written_and_self_checked": "SHA256SUMS の作成と自己検証が残っていることを確かめる"},
    #   "処理": ["sha256sum でアーカイブと manifest を作ることを確かめる", "sha256sum --check があることを確かめる"],
    #   "補足": ["checksum だけでは真正性を示せないため、attestation の検査と組で扱う"]
    # }
    def test_checksum_is_written_and_self_checked(self) -> None:
        self.assertIn("sha256sum KadokaShougiAI-linux-x86_64.tar.gz > SHA256SUMS", self.text)
        self.assertIn("sha256sum --check SHA256SUMS", self.text)

    # {
    #   "責務": {"test_attestation_covers_archive_and_manifest": "attestation の対象に tar.gz と SHA256SUMS の両方が含まれることを確かめる"},
    #   "処理": ["attest-build-provenance の subject-path を読む", "両方のパスが含まれることを確かめる"],
    #   "補足": ["片方だけになると、改ざんされた側を検証できなくなる"]
    # }
    def test_attestation_covers_archive_and_manifest(self) -> None:
        self.assertIn("actions/attest-build-provenance@v2", self.text)
        self.assertIn(ARCHIVE, self.text)
        self.assertIn(MANIFEST, self.text)

    # {
    #   "責務": {"test_attestations_are_verified_in_ci": "CI 内で両方の attestation を gh attestation verify で検証することを確かめる"},
    #   "処理": ["gh attestation verify が archive と manifest の両方に掛かることを確かめる"],
    #   "補足": ["検証失敗で job が失敗する（set -euo pipefail）ことも同時に確かめる"]
    # }
    def test_attestations_are_verified_in_ci(self) -> None:
        self.assertIn(f"gh attestation verify {ARCHIVE} --repo", self.text)
        self.assertIn(f"gh attestation verify {MANIFEST} --repo", self.text)
        self.assertIn("set -euo pipefail", self.text)

    # {
    #   "責務": {"test_permissions_are_limited": "OIDC と attestation の権限が package job に限られ、全体は読み取りのみであることを確かめる"},
    #   "処理": ["トップレベルの permissions が contents: read のみであることを確かめる", "id-token と attestations の write が存在することを確かめる"],
    #   "補足": ["write 権限を job 全体へ広げると、他の手順へ権限が渡るため検査する"]
    # }
    def test_permissions_are_limited(self) -> None:
        top = self.text.split("\njobs:", 1)[0]
        self.assertIn("permissions:\n  contents: read", top)
        self.assertNotIn("write", top)
        self.assertIn("id-token: write", self.text)
        self.assertIn("attestations: write", self.text)

    # {
    #   "責務": {"test_workflow_does_not_publish_release": "GitHub Release への公開や、署名の無い配布経路が無いことを確かめる"},
    #   "処理": ["gh release と既知の release 公開 action が無いことを確かめる"],
    #   "補足": ["公開は主担当の検証確認後の別作業とする（ARTIFACT_ATTESTATION.md の方針）"]
    # }
    def test_workflow_does_not_publish_release(self) -> None:
        self.assertNotIn("gh release", self.text)
        self.assertNotIn("action-gh-release", self.text)
        self.assertNotIn("softprop", self.text)

    # {
    #   "責務": {"test_readmes_link_verification_steps": "日本語・英語の README から利用者向けの検証手順へ辿れることを確かめる"},
    #   "処理": ["README.md と README.en.md を読む", "ARTIFACT_ATTESTATION.md へのリンクが両方にあることを確かめる"],
    #   "補足": ["リンク先の存在は tools/check_links.py が確かめる"]
    # }
    def test_readmes_link_verification_steps(self) -> None:
        link = "doc/release/ARTIFACT_ATTESTATION.md"
        for name in ("README.md", "README.en.md"):
            with self.subTest(readme=name):
                text = (REPO / name).read_text(encoding="utf-8")
                self.assertIn(link, text)


if __name__ == "__main__":
    unittest.main()
