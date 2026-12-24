"""番犬ヌーヌーの外部データ承認の記録の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import external_approval as ea  # noqa: E402


# {
#   "責務": {"ExternalApprovalTest": "外部データの承認の値・保存・要求の検査を行う"},
#   "処理": ["承認者 ID と承認日時の検査を確かめる", "記録の辞書と保存の動作を確かめる", "承認が無い外部データの拒否を確かめる"],
#   "補足": ["期待値は手計算で書く", "承認者 ID は氏名やメールアドレスを使わない不透明な値にする"]
# }
class ExternalApprovalTest(unittest.TestCase):
    # {
    #   "責務": {"_approval": "正しい承認の値を作る"},
    #   "戻り値": "ExternalApproval"
    # }
    @staticmethod
    def _approval() -> ea.ExternalApproval:
        return ea.ExternalApproval(approver_id="reviewer-01", approved_at="2026-12-23T10:00:00+09:00")

    def test_valid_approval_is_accepted(self) -> None:
        approval = self._approval()
        self.assertEqual(approval.approver_id, "reviewer-01")

    def test_approver_id_rejects_empty_space_and_at_sign(self) -> None:
        for bad in ("", "a b", "user@example", "a\tb"):
            with self.subTest(approver_id=bad):
                with self.assertRaises(ValueError):
                    ea.ExternalApproval(approver_id=bad, approved_at="2026-12-23T10:00:00+00:00")

    def test_approved_at_requires_timezone_and_iso_format(self) -> None:
        for bad in ("", "2026-12-23T10:00:00", "yesterday", "2026/12/23 10:00 +09:00"):
            with self.subTest(approved_at=bad):
                with self.assertRaises(ValueError):
                    ea.ExternalApproval(approver_id="reviewer-01", approved_at=bad)

    def test_record_has_exact_three_keys(self) -> None:
        record = ea.external_approval_record("0123456789abcdef", self._approval())
        self.assertEqual(
            record,
            {
                "dataset_id": "0123456789abcdef",
                "approver_id": "reviewer-01",
                "approved_at": "2026-12-23T10:00:00+09:00",
            },
        )

    def test_dataset_id_rejects_path_like_values(self) -> None:
        for bad in ("", "../x", "a/b", "a b", "x" * 65):
            with self.subTest(dataset_id=bad):
                with self.assertRaises(ValueError):
                    ea.external_approval_record(bad, self._approval())

    def test_dataset_id_length_boundary_is_64_chars(self) -> None:
        # 16 桁の表示長は仮の値です（#202、#511）。ここでは保存用の上限 64 文字だけを検査します。
        ok_id = "x" * 64
        record = ea.external_approval_record(ok_id, self._approval())
        self.assertEqual(record["dataset_id"], ok_id)
        with self.assertRaises(ValueError):
            ea.external_approval_record("x" * 65, self._approval())
        with self.assertRaises(ValueError):
            ea.external_approval_record("a.b", self._approval())

    def test_write_creates_file_and_same_content_is_idempotent(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp) / "approvals"
            path = ea.write_external_approval_record(directory, "ds_1", self._approval())
            self.assertEqual(path, directory / "ds_1.approval.json")
            data = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(data["approver_id"], "reviewer-01")
            again = ea.write_external_approval_record(directory, "ds_1", self._approval())
            self.assertEqual(again, path)

    def test_write_refuses_to_overwrite_different_content(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            ea.write_external_approval_record(directory, "ds_1", self._approval())
            other = ea.ExternalApproval(approver_id="reviewer-02", approved_at="2026-12-24T10:00:00+09:00")
            with self.assertRaises(ValueError):
                ea.write_external_approval_record(directory, "ds_1", other)

    def test_read_returns_saved_approval_and_none_when_missing(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            self.assertIsNone(ea.read_external_approval_record(directory, "ds_1"))
            ea.write_external_approval_record(directory, "ds_1", self._approval())
            self.assertEqual(ea.read_external_approval_record(directory, "ds_1"), self._approval())

    def test_read_refuses_broken_or_mismatched_record(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            path = directory / "ds_1.approval.json"
            ea.write_external_approval_record(directory, "ds_1", self._approval())
            data = json.loads(path.read_text(encoding="utf-8"))
            data["dataset_id"] = "ds_2"
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaises(ValueError):
                ea.read_external_approval_record(directory, "ds_1")
            path.write_text("{ broken", encoding="utf-8")
            with self.assertRaises(ValueError):
                ea.read_external_approval_record(directory, "ds_1")
            path.write_text(json.dumps({"dataset_id": "ds_1", "approver_id": "a@b", "approved_at": "2026-12-23T10:00:00+09:00"}), encoding="utf-8")
            with self.assertRaises(ValueError):
                ea.read_external_approval_record(directory, "ds_1")
            with self.assertRaises(ValueError):
                ea.read_external_approval_record(directory, "a.b")

    def test_external_data_without_approval_is_refused(self) -> None:
        with self.assertRaises(ValueError):
            ea.require_external_approval(True, None)
        ea.require_external_approval(True, self._approval())
        ea.require_external_approval(False, None)


if __name__ == "__main__":
    unittest.main()
