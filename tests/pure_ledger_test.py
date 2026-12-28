"""名前なし Pure AI の判定台帳の検査（#473）の試験。"""

# モジュール: 現行の台帳が矛盾なしであることと、壊した台帳を検出することを確かめる。

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
sys.dont_write_bytecode = True

import check_pure_ledger as ledger  # noqa: E402


# {"責務":{"PureLedgerTest":"台帳の検査の正常系と異常系を確かめる"},
#  "フィールド":{"rows":"現行の台帳の行","doc":"現行の台帳文書"}}
class PureLedgerTest(unittest.TestCase):
    # {"責務":{"setUp":"現行の台帳と文書を読む"},"処理":["TSVを解析する","文書を読む"],
    #  "引数":{},"戻り値":{}}
    def setUp(self):
        with open(ledger.TSV, encoding="utf-8") as stream:
            self.rows = ledger.parse(stream.read())
        with open(ledger.DOC, encoding="utf-8") as stream:
            self.doc = stream.read()

    # {"責務":{"test_current_ledger_is_consistent":"現行の台帳に矛盾がないことを確かめる"},
    #  "処理":["検査を実行する","常設の総数を確かめる"],"引数":{},"戻り値":{}}
    def test_current_ledger_is_consistent(self):
        self.assertEqual(ledger.check(self.rows, self.doc), [])
        self.assertEqual(len(ledger.standing_ids(self.rows)), 59)

    # {"責務":{"test_detects_missing_and_broken_rows":"欠けた行と壊れた参照の検出を確かめる"},
    #  "処理":["1行を除いた台帳を検査する","統合先を壊した台帳を検査する","文書の行を除いて検査する"],
    #  "引数":{},"戻り値":{}}
    def test_detects_missing_and_broken_rows(self):
        self.assertTrue(ledger.check(self.rows[1:], self.doc))
        broken = [dict(row) for row in self.rows]
        next(row for row in broken if row["verdict"] == "merged")["target"] = "pure_nothing"
        self.assertTrue(any("統合先" in error for error in ledger.check(broken, self.doc)))
        without = "\n".join(line for line in self.doc.split("\n") if not line.startswith("| `pure_minimax`"))
        self.assertTrue(any("一覧" in error for error in ledger.check(self.rows, without)))

    # {"責務":{"test_parse_rejects_bad_columns":"列の不正を拒否することを確かめる"},
    #  "処理":["列名が違う本文を解析する","列数が違う本文を解析する"],"引数":{},"戻り値":{}}
    def test_parse_rejects_bad_columns(self):
        with self.assertRaises(ValueError):
            ledger.parse("a\tb\n")
        with self.assertRaises(ValueError):
            ledger.parse("\t".join(ledger.HEADER) + "\nonly\n")


if __name__ == "__main__":
    unittest.main()
