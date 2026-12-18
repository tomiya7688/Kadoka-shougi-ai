"""ユキムラの探索・評価（kadoka_yuki）が汎用の Alpha-Beta Preset（tools/alpha_beta）に依存しないことを確かめる unittest（Issue #305 完了条件「NNUE / Alpha-Beta汎用Presetとの分離」）。"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
YUKI_DIR = REPO_ROOT / "tools" / "yuki_search"


# {
#   "責務": {"link_targets": "CMakeLists.txt から、指定した対象のリンク先（PUBLIC・PRIVATE）の一覧を返す"},
#   "処理": ["target_link_libraries の呼び出しを探す", "対象名が一致するものの依存名を集める"],
#   "引数": {"target": "CMake の対象名"},
#   "戻り値": {"names": "リンク先の名前の集合"}
# }
def link_targets(target: str) -> set[str]:
    text = (REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    names: set[str] = set()
    for match in re.finditer(r"target_link_libraries\(\s*" + re.escape(target) + r"\s+([^)]*)\)", text):
        names.update(word for word in match.group(1).split() if word not in ("PUBLIC", "PRIVATE", "INTERFACE"))
    return names


class SeparationTest(unittest.TestCase):
    def test_library_does_not_link_generic_alpha_beta(self) -> None:
        self.assertEqual(link_targets("kadoka_yuki"), {"kadoka_shogi_core"})
        self.assertNotIn("kadoka_shogi_alpha_beta", link_targets("kadoka_yuki_participant"))
        self.assertNotIn("kadoka_shogi_alpha_beta", link_targets("kadoka_yuki_cli"))

    def test_sources_do_not_include_generic_alpha_beta(self) -> None:
        for path in list((YUKI_DIR / "include").rglob("*.hpp")) + list((YUKI_DIR / "src").glob("*.cpp")) + [YUKI_DIR / "yuki_cli.cpp"]:
            self.assertNotIn("kadoka/alpha_beta", path.read_text(encoding="utf-8"), str(path))

    def test_generic_alpha_beta_does_not_depend_on_yuki(self) -> None:
        for path in (REPO_ROOT / "tools" / "alpha_beta").rglob("*"):
            if path.is_file():
                self.assertNotIn("kadoka/yuki", path.read_text(encoding="utf-8"), str(path))

    def test_only_datagen_uses_the_generic_teacher(self) -> None:
        self.assertIn("kadoka_shogi_alpha_beta", link_targets("kadoka_yuki_datagen"))


if __name__ == "__main__":
    unittest.main()
