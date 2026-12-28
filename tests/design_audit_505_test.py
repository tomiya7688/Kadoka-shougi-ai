#!/usr/bin/env python3
# { "責務": "#505 の監査表が台帳の対象を漏れなく含み、判定基準を満たすことを検査する" }
"""監査の基準は doc/development/AUDIT_505_CRITERIA.md を参照する。"""

import importlib.util
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
DEVELOPMENT = ROOT / "doc/development"
AUDIT = DEVELOPMENT / "audit_505"
TABLES = ("named", "pure", "data_gen")
COLUMNS = ["id", "name", "issue", "learn", "preset", "info", "growth", "time", "objective",
           "state", "inference", "training", "failure", "experiment", "adoption"]
CODES = {"learn": {"none", "learned", "optional"}, "preset": {"none", "alpha-beta", "mcts-puct"},
         "info": {"B0", "B1", "B2", "B3"}, "growth": {"G0", "G1", "G2", "G3"},
         "time": {"T0", "T1", "T2", "T3"}}
FORBIDDEN = ("実装が容易", "実装が簡単", "開発工数", "最小実装")
PLACEHOLDERS = ("TODO", "仮の", "暫定", "未定")  # 検査対象の語（#505）

spec = importlib.util.spec_from_file_location("expand_data_gen", ROOT / "tools/design_audit/expand_data_gen.py")
expand_data_gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(expand_data_gen)


# { "責務": "区切り文字 | の監査表を読む", "処理": "各行を | で分割する", "引数": "表の名前", "戻り値": "見出しと行（列の一覧）" }
def load(table):
    lines = (AUDIT / f"{table}.psv").read_text(encoding="utf-8").splitlines()
    return lines[0].split("|"), [line.split("|") for line in lines[1:]]


# { "責務": "1 行が判定基準に反する点を列挙する", "処理": "列数、区分、学習の整合、禁止語、仮の値（#505）を調べる", "引数": "列の一覧", "戻り値": "違反の説明の一覧" }
def violations(cells):
    if len(cells) != len(COLUMNS):
        return ["列数が違う"]
    row = dict(zip(COLUMNS, cells))
    found = [f"{key} が空" for key, value in row.items() if not value.strip()]
    found += [f"{key} の値が不正" for key, allowed in CODES.items() if row[key] not in allowed]
    training = row["training"]
    if row["learn"] == "none" and (not training.startswith("非学習") or row["growth"] not in ("G0", "G2")):
        found.append("非学習型に学習を課している")
    if row["learn"] == "optional" and not training.startswith("任意"):
        found.append("任意学習の記述が任意で始まらない")
    if row["learn"] == "learned" and (training.startswith(("非学習", "任意")) or row["growth"] == "G0"):
        found.append("学習型の学習記述が無い")
    text = "|".join(cells)
    found += [f"禁止の基準: {word}" for word in FORBIDDEN if word in text]
    found += [f"仮の値に Issue 番号が無い: {key}" for key, value in row.items()  # #505
              if any(word in value for word in PLACEHOLDERS) and not re.search(r"#\d+", value)]
    return found


# { "責務": "名簿の節から対象の識別子を取り出す", "処理": "表の行を正規表現で読み、#361 は 4 体に展開する", "引数": "なし", "戻り値": "名前付きと名前なしの識別子集合" }
def roster_ids():
    text = (DEVELOPMENT / "FIRST_LEAGUE_ROSTER.md").read_text(encoding="utf-8")
    named_part, pure_part = text.split("## 名前なし手法単体AI")
    named = set()
    for number in re.findall(r"^\| [^|]+\| \[#(\d+)\]", named_part, re.MULTILINE):
        named |= {f"n361-lv{level}" for level in range(1, 5)} if number == "361" else {f"n{number}"}
    return named, set(re.findall(r"^\| `(pure_\w+)`", pure_part, re.MULTILINE))


class DesignAudit505Test(unittest.TestCase):
    # { "責務": "全行が列と判定基準を満たすことを確かめる", "処理": "全表の全行を violations に掛ける", "引数": "なし", "戻り値": "なし" }
    def test_rows_satisfy_criteria(self):
        for table in TABLES:
            header, rows = load(table)
            self.assertEqual(COLUMNS, header, table)
            for cells in rows:
                self.assertEqual([], violations(cells), f"{table}: {cells[0]}")

    # { "責務": "対象台帳の識別子が過不足なく 1 回ずつ現れることを確かめる", "処理": "名簿の集合と表の識別子を比較する", "引数": "なし", "戻り値": "なし" }
    def test_targets_are_covered(self):
        named, pure = roster_ids()
        self.assertEqual((103, 59), (len(named), len(pure)))
        for table, expected in (("named", named), ("pure", pure)):
            ids = [cells[0] for cells in load(table)[1]]
            self.assertEqual(len(ids), len(set(ids)), table)
            self.assertEqual(expected, set(ids), table)

    # { "責務": "データ生成参加者の表が 60 件で生成元と一致することを確かめる", "処理": "生成結果と保存内容を比較する", "引数": "なし", "戻り値": "なし" }
    def test_data_generation_table_matches_source(self):
        text = (AUDIT / "data_gen.psv").read_text(encoding="utf-8")
        self.assertEqual("\n".join(expand_data_gen.build_rows()) + "\n", text)
        self.assertEqual(60, len({cells[0] for cells in load("data_gen")[1]}))

    # { "責務": "別の個体が同じ目的と推論を持たないことを確かめる（全員を同じモデルにしない）", "処理": "目的と推論の組の重複を調べる", "引数": "なし", "戻り値": "なし" }
    def test_individual_designs_are_distinct(self):
        seen = {}
        for table in TABLES:
            for cells in load(table)[1]:
                key = (cells[8], cells[10])
                self.assertNotIn(key, seen, f"{cells[0]} と {seen.get(key)}")
                seen[key] = cells[0]

    # { "責務": "353 件の台帳の判定が監査表と矛盾しないことを確かめる", "処理": "判定ごとに統合先の実在と 59 件との対応を調べる", "引数": "なし", "戻り値": "なし" }
    def test_candidate_ledger_is_consistent(self):
        header, rows = load("pure_ledger")
        self.assertEqual(["id", "source", "disposition", "into", "reason"], header)
        self.assertEqual(353, len({cells[0] for cells in rows}))
        pure = {cells[0] for cells in load("pure")[1]}
        named = {cells[0].split("-")[0] for cells in load("named")[1]}
        for identifier, _, disposition, into, reason in rows:
            self.assertTrue(reason, identifier)
            self.assertEqual(identifier in pure, disposition == "independent", identifier)
            if disposition in ("independent", "preset"):
                self.assertIn(into, pure, identifier)
            elif disposition == "named":
                self.assertTrue(set(into.split()) <= named, identifier)
            else:
                self.assertIn(disposition, ("part", "out"), identifier)

    # { "責務": "追加提案が判定基準を満たし 59 件と重ならないことを確かめる", "処理": "提案の全行を violations に掛けて識別子を比較する", "引数": "なし", "戻り値": "なし" }
    def test_proposals_satisfy_criteria(self):
        header, rows = load("pure_proposals")
        self.assertEqual(COLUMNS, header)
        pure = {cells[0] for cells in load("pure")[1]}
        for cells in rows:
            self.assertEqual([], violations(cells), cells[0])
            self.assertNotIn(cells[0], pure)

    # { "責務": "検査が違反を実際に検出することを確かめる", "処理": "壊した行を検査して違反が出ることを見る", "引数": "なし", "戻り値": "なし" }
    def test_violations_are_detected(self):
        base = load("pure")[1][0]
        for column, value in (("learn", "none"), ("info", "B9"), ("failure", ""),
                              ("adoption", "実装が簡単なら採用"), ("state", "仮の値")):  # 検出確認用（#505）
            broken = list(base)
            broken[COLUMNS.index(column)] = value
            self.assertNotEqual([], violations(broken), column)


if __name__ == "__main__":
    unittest.main()
