"""番犬ヌーヌーの OpeningBridge（分割 2）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import os
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import opening_bridge as ob  # noqa: E402

# 試験用の bridge。book の TSV を読み、標準入力の局面ごとに候補と END を返す。
# 局面の識別子が "__FAIL__" の時は終了コード 1 で失敗する。"__BROKEN__" の時は END を返さない。
_FAKE_BRIDGE = textwrap.dedent(
    """\
    import sys
    book_path = sys.argv[2]
    rows = {}
    for line in open(book_path, encoding="utf-8"):
        pid, _sfen, usi, conf, weight = line.rstrip("\\n").split("\\t")
        rows.setdefault(pid, []).append((usi, conf, weight))
    for pid in (line.rstrip("\\n") for line in sys.stdin):
        if pid == "__FAIL__":
            sys.stderr.write("illegal move in book\\n")
            sys.exit(1)
        if pid == "__BROKEN__":
            sys.stdout.write("7f\\t0.5\\n")
            continue
        for usi, conf, weight in rows.get(pid, []):
            sys.stdout.write(f"{usi}\\t{conf}\\t{weight}\\n")
        sys.stdout.write("END\\n")
    """
)


def _entry(position_id: str = "A1", usi: str = "7g7f", confidence: float = 0.5, weight: float = 2.0) -> ob.OpeningBookEntry:
    return ob.OpeningBookEntry(position_id, "sfen-x", usi, confidence, weight)


# {
#   "責務": {"OpeningBridgeTest": "定跡の行の検査・TSV 化・信頼度の更新・bridge の入出力の解析を確かめる"},
#   "処理": ["行の入力検査を確かめる", "TSV の形式と重複の拒否を確かめる", "信頼度の更新式を手計算で確かめる", "試験用 bridge で候補の受け取りを確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の合法手は検査しない（C++ 側の仕事）"]
# }
class OpeningBridgeTest(unittest.TestCase):
    # {
    #   "責務": {"test_entry_rejects_invalid_fields": "空の項目、禁止文字、範囲外の信頼度・重みを拒否することを確かめる"},
    #   "処理": ["空の識別子を拒否する", "タブを含む USI を拒否する", "信頼度 1.5 と重み -1 を拒否する"]
    # }
    def test_entry_rejects_invalid_fields(self) -> None:
        with self.assertRaises(ValueError):
            _entry(position_id="")
        with self.assertRaises(ValueError):
            _entry(usi="7g\t7f")
        with self.assertRaises(ValueError):
            _entry(confidence=1.5)
        with self.assertRaises(ValueError):
            _entry(weight=-1.0)

    # {
    #   "責務": {"test_book_to_tsv_format_and_duplicates": "TSV の列の並びと順序、同じ組の重複の拒否を確かめる"},
    #   "処理": ["2 行を逆順で渡し、識別子と USI の順に並ぶことを見る", "信頼度と重みが小数 6 桁で出ることを見る", "同じ組の重複を拒否する"]
    # }
    def test_book_to_tsv_format_and_duplicates(self) -> None:
        text = ob.book_to_tsv([_entry("B2", "2h2g", 0.25, 3.0), _entry("A1", "7g7f", 0.5, 2.0)])
        self.assertEqual(text, "A1\tsfen-x\t7g7f\t0.500000\t2.000000\nB2\tsfen-x\t2h2g\t0.250000\t3.000000\n")
        self.assertEqual(ob.book_to_tsv([]), "")
        with self.assertRaises(ValueError):
            ob.book_to_tsv([_entry("A1", "7g7f"), _entry("A1", "7g7f", 0.9, 1.0)])

    # {
    #   "責務": {"test_tune_entries_formula": "信頼度と重みの更新式を手計算の値で確かめる"},
    #   "処理": ["勝ち 3・対局 4 の行を、事前分布 (1, 2) で更新する", "結果の無い行が事前分布の値になることを見る", "勝ち数が対局数を超えると拒否する"],
    #   "補足": ["信頼度 (3+1)/(4+2)=0.666667、重み 4+2=6。結果なしは信頼度 1/2=0.5、重み 2"]
    # }
    def test_tune_entries_formula(self) -> None:
        config = ob.OpeningTuningConfig(prior_wins=1.0, prior_games=2.0)
        entries = [_entry("A1", "7g7f"), _entry("A1", "2g2f")]
        tuned = ob.tune_entries(entries, {("A1", "7g7f"): (3, 4)}, config)
        self.assertAlmostEqual(tuned[0].confidence, 4.0 / 6.0)
        self.assertAlmostEqual(tuned[0].weight, 6.0)
        self.assertAlmostEqual(tuned[1].confidence, 0.5)
        self.assertAlmostEqual(tuned[1].weight, 2.0)
        # 入力は変えない
        self.assertEqual(entries[0].confidence, 0.5)
        with self.assertRaises(ValueError):
            ob.tune_entries(entries, {("A1", "7g7f"): (5, 4)}, config)

    # {
    #   "責務": {"test_config_rejects_bad_prior": "事前分布の範囲外の値を拒否することを確かめる"},
    #   "処理": ["対局数 0 を拒否する", "勝ち数が対局数を超えると拒否する"]
    # }
    def test_config_rejects_bad_prior(self) -> None:
        with self.assertRaises(ValueError):
            ob.OpeningTuningConfig(prior_wins=0.0, prior_games=0.0)
        with self.assertRaises(ValueError):
            ob.OpeningTuningConfig(prior_wins=3.0, prior_games=2.0)

    # {
    #   "責務": {"test_candidates_through_fake_bridge": "試験用 bridge で候補の受け取り・候補が無い局面・失敗・END 不足を確かめる"},
    #   "処理": [
    #     "TSV を書き、試験用 bridge で 2 局面を問い合わせる",
    #     "候補が無い局面は空の列になることを見る",
    #     "終了コード 1 は OpeningBridgeError になることを見る",
    #     "END の無い出力は OpeningBridgeError になることを見る"
    #   ]
    # }
    def test_candidates_through_fake_bridge(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            script = os.path.join(tmp, "fake_bridge.py")
            with open(script, "w", encoding="utf-8") as handle:
                handle.write(_FAKE_BRIDGE)
            book = os.path.join(tmp, "book.tsv")
            bridge = ob.OpeningBridge([sys.executable, script], book)
            self.assertEqual(bridge.name(), "banken_nunu_bridge")
            bridge.write_book([_entry("A1", "7g7f", 0.5, 2.0), _entry("A1", "2g2f", 0.25, 1.0)])
            result = bridge.candidates(["A1", "Z9"])
            self.assertEqual(
                [(row.usi, row.confidence, row.weight) for row in result["A1"]],
                [("2g2f", 0.25, 1.0), ("7g7f", 0.5, 2.0)],
            )
            self.assertEqual(result["Z9"], [])
            with self.assertRaises(ob.OpeningBridgeError):
                bridge.candidates(["__FAIL__"])
            with self.assertRaises(ob.OpeningBridgeError):
                bridge.candidates(["__BROKEN__"])
            with self.assertRaises(ValueError):
                bridge.candidates(["bad\tid"])


if __name__ == "__main__":
    unittest.main()
