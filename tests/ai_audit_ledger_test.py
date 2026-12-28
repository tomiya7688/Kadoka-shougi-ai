#!/usr/bin/env python3
"""#505 監査台帳の生成器の試験。"""

import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ai_audit_ledger as ledger  # noqa: E402


# {
#   "責務": "台帳の件数、解析、実際の文書との一致を確かめる"
# }
class LedgerTest(unittest.TestCase):
    # {
    #   "責務": "データ生成参加者が60件で重複しないことを確かめる"
    # }
    def test_data_league_ids(self):
        ids = ledger.data_league_ids()
        self.assertEqual(60, len(ids))
        self.assertEqual(60, len(set(ids)))

    # {
    #   "責務": "現行の構築キューの Pure 候補が59件で重複しないことを確かめる"
    # }
    def test_pure_candidates(self):
        names = ledger.pure_candidates((ROOT / ledger.QUEUE).read_text(encoding="utf-8"))
        self.assertEqual(59, len(names))
        self.assertEqual(59, len(set(names)))

    # {
    #   "責務": "監査文書の30件が重複せず、現行の Pure 候補に含まれることを確かめる"
    # }
    def test_audited_pure(self):
        audited = ledger.audited_pure((ROOT / ledger.PURE_AUDIT).read_text(encoding="utf-8"))
        names = ledger.pure_candidates((ROOT / ledger.QUEUE).read_text(encoding="utf-8"))
        self.assertEqual(30, len(audited))
        self.assertEqual(30, len(set(audited)))
        self.assertLessEqual(set(audited), set(names))

    # {
    #   "責務": "カタログの節から番号と分類を読み、分類が無い節は不明にすることを確かめる"
    # }
    def test_catalog_issues(self):
        text = "### #1 甲\n\n- 分類: 強さ（根拠）\n\n### #2 乙\n"
        self.assertEqual([(1, "甲", "強さ"), (2, "乙", "不明")], ledger.catalog_issues(text))

    # {
    #   "責務": "表の余白の違いを無視し、内容の違いは残すことを確かめる"
    # }
    def test_normalize(self):
        self.assertEqual(ledger.normalize("| a   | b |\n| --- | ----- |"), ledger.normalize("|a|b|\n|---|---|"))
        self.assertNotEqual(ledger.normalize("| 監査済み |"), ledger.normalize("| 未監査 |"))

    # {
    #   "責務": "保存済みの台帳が現行の文書から作った内容と一致することを確かめる"
    # }
    def test_ledger_is_current(self):
        self.assertEqual(0, ledger.main(["--root", str(ROOT), "--check"]))


if __name__ == "__main__":
    unittest.main()
