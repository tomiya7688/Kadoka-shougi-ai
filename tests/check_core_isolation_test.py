"""check_core_isolation の試験。

責務: 違反のある木を検出し、違反の無い木を通すことを確かめる。
"""

import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))

from check_core_isolation import violations


class CoreIsolationTest(unittest.TestCase):
    """責務: violations の判定を確かめる。"""

    def test_detects_ai_include_and_link(self):
        """責務: AI の include とリンクを検出し、除くと通ることを確かめる。"""
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
            root = Path(directory)
            (root / "engine" / "src").mkdir(parents=True)
            source = root / "engine" / "src" / "a.cpp"
            source.write_text('#include "kadoka/rom/rom_engine.hpp"\n', encoding="utf-8")
            cmake = root / "CMakeLists.txt"
            cmake.write_text("target_link_libraries(kadoka_shogi_core PUBLIC kadoka_shogi_rom)\n", encoding="utf-8")
            self.assertEqual(len(violations(root)), 2)
            source.write_text("#include <vector>\n", encoding="utf-8")
            cmake.write_text("\n", encoding="utf-8")
            self.assertEqual(violations(root), [])

    def test_repository_is_isolated(self):
        """責務: このリポジトリの Core に違反が無いことを確かめる。"""
        self.assertEqual(violations(Path(__file__).resolve().parent.parent), [])


if __name__ == "__main__":
    unittest.main()
