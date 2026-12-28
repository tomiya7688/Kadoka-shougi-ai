"""Core（engine/）が AI 固有の部品へ依存していないことを検査する。

責務: engine/ の include と、CMake の kadoka_shogi_core のリンク先を調べる（Issue #382）。
処理: "kadoka/..." の include は engine/include にある見出しだけを許す。Core はライブラリをリンクしない。
引数: --root リポジトリの場所（省略時はこのファイルの1つ上）。
戻り値: 違反が無ければ 0、あれば 1。
副作用: なし（読み取りのみ）。
"""

import argparse
import re
import sys
from pathlib import Path

INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)
LINK = re.compile(r"target_link_libraries\(\s*kadoka_shogi_core\s+([^)]*)\)")


def violations(root: Path) -> list[str]:
    """責務: 違反の一覧を返す。

    引数: root リポジトリの場所。
    戻り値: 違反の説明の列。engine/ に C++ が無ければそれも違反とする。
    """
    engine = root / "engine"
    sources = sorted(p for p in engine.rglob("*") if p.suffix in (".cpp", ".hpp"))
    if not sources:
        return ["engine/ に検査対象がありません"]
    found = []
    for path in sources:
        for name in INCLUDE.findall(path.read_text(encoding="utf-8")):
            if not (engine / "include" / name).is_file():
                found.append(f"{path.relative_to(root)}: Core 外の include {name}")
    for target in LINK.findall((root / "CMakeLists.txt").read_text(encoding="utf-8")):
        if "kadoka_" in target:
            found.append(f"CMakeLists.txt: kadoka_shogi_core のリンク先 {target.strip()}")
    return found


def main() -> int:
    """責務: 検査を実行して結果を出力する。

    戻り値: 終了コード。
    """
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    found = violations(parser.parse_args().root)
    for line in found:
        print(line)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
