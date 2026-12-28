# {
#   "責務": "tools/clang_tidy_gate.py の解析・比較・基準ファイルの読み書きを検証する"
# }
"""clang_tidy_gate の単体試験です。"""

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))

import clang_tidy_gate as gate


# {
#   "責務": "clang_tidy_gate の試験をまとめる"
# }
class ClangTidyGateTest(unittest.TestCase):
    # {
    #   "責務": "同じ指摘の重複除去と件数の集計を確認する",
    #   "戻り値": "なし"
    # }
    def test_parse_and_count(self):
        line = "/r/engine/a.hpp:3:5: error: x [bugprone-a,-warnings-as-errors]\n"
        found = gate.parse_diagnostics(line + line + "note\n", "/r")
        self.assertEqual(gate.count_findings(found), {("engine/a.hpp", "bugprone-a"): 1})

    # {
    #   "責務": "増加と減少が別々に報告されることを確認する",
    #   "戻り値": "なし"
    # }
    def test_compare(self):
        increased, decreased = gate.compare({("a", "x"): 2, ("b", "x"): 1}, {("a", "x"): 1, ("c", "x"): 1})
        self.assertEqual(increased, [(("a", "x"), 1, 2), (("b", "x"), 0, 1)])
        self.assertEqual(decreased, [(("c", "x"), 1, 0)])

    # {
    #   "責務": "基準の往復と、Issue 番号の無い行の拒否を確認する",
    #   "戻り値": "なし"
    # }
    def test_baseline_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "baseline.txt")
            gate.save_baseline(path, 18, {("a.cpp", "x"): 2, ("b.cpp", "x"): 0})
            self.assertEqual(gate.load_baseline(path), (18, {("a.cpp", "x"): 2}))
            with open(path, "a", encoding="utf-8") as stream:
                stream.write("c.cpp x 1\n")
            with self.assertRaises(gate.GateError):
                gate.load_baseline(path)


if __name__ == "__main__":
    unittest.main()
