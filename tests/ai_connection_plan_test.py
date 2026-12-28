"""全公式AIの接続・登録計画（#498）の表が、接続レビューと手法単体の台帳を漏れなく覆うことを検査する。"""

import re
import unittest
from pathlib import Path

DOC_DIR = Path(__file__).resolve().parents[1] / "doc" / "development"


# {
#   "責務": {"table_rows": "指定した設計書から、番号で始まる表の行をセルの一覧にする"},
#   "処理": ["指定の節だけを切り出す", "番号で始まる行を区切り記号で分ける"],
#   "引数": {"name": "設計書のファイル名", "heading": "対象の節の見出しの先頭。空なら全文"},
#   "戻り値": {"rows": "行ごとのセルの一覧"},
#   "エラー": {"IndexError": "指定の節が無いとき"}
# }
def table_rows(name: str, heading: str = "") -> list[list[str]]:
    text = (DOC_DIR / name).read_text(encoding="utf-8")
    if heading:
        text = text.split("\n## " + heading, 1)[1].split("\n## ", 1)[0]
    return [
        [cell.strip() for cell in line.strip().strip("|").split("|")]
        for line in text.splitlines()
        if re.match(r"\|\s*\d+\s*\|", line)
    ]


# {
#   "責務": {"AiConnectionPlanTest": "計画の表の件数、対象、登録名、必須欄を検査する"},
#   "処理": ["計画書の名前付きと名前なしの表を読み、台帳と照合する"]
# }
class AiConnectionPlanTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "各試験で使う二つの表を読む"},
    #   "処理": ["第5章と第6章の行を読む"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def setUp(self):
        self.named = table_rows("AI_CONNECTION_PLAN.md", "5. ")
        self.pure = table_rows("AI_CONNECTION_PLAN.md", "6. ")

    # {
    #   "責務": {"test_covers_every_ai": "名前付き103体と手法単体59体が過不足なく並ぶことを確かめる"},
    #   "処理": ["名前付きは接続レビューのAI名と照合する", "手法単体は台帳の識別子と照合する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_covers_every_ai(self):
        review = table_rows("AI_IMPLEMENTATION_CONNECTION_REVIEW.md", "4. ")
        names = [row[1] for row in review if row[2] == "名前付き"]
        self.assertEqual(len(names), 103)
        self.assertEqual([row[1] for row in self.named], names)
        ledger = re.findall(
            r"^\|\s*`(pure_\w+)`\s*\|",
            (DOC_DIR / "PURE_TECHNIQUE_AI_QUEUE.md").read_text(encoding="utf-8"),
            re.MULTILINE,
        )
        self.assertEqual(len(ledger), 59)
        self.assertEqual([row[1].strip("`") for row in self.pure], ledger)

    # {
    #   "責務": {"test_registration_fields": "family の一意性と形式、種別、学習区分、fixture の記入を確かめる"},
    #   "処理": ["family を Registry の token 規則で検査する", "種別と学習区分の整合を検査する", "全セルが空でないか見る"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_registration_fields(self):
        families = [row[3].strip("`") for row in self.named]
        families += [row[1].strip("`") for row in self.pure]
        self.assertEqual(len(families), len(set(families)))
        for family in families:
            self.assertRegex(family, r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
        kinds = [(row[6], row[8]) for row in self.named]
        kinds += [(row[4], row[5]) for row in self.pure]
        for kind, learning in kinds:
            self.assertIn(learning, ("学習型", "非学習", "未確定"))
            self.assertIn(kind, ("classical", "external", "experimental"))
            if kind != "external":
                self.assertEqual(kind == "experimental", learning == "学習型")
        for row in self.named + self.pure:
            self.assertNotIn("", row)


if __name__ == "__main__":
    unittest.main()
