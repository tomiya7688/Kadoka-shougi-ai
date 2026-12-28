#!/usr/bin/env python3
"""ユキムラ固有の実装と汎用の Preset・探索が分離していることを確かめる（Issue #305）。"""

import pathlib
import sys

# 汎用の Technique / Preset の置き場。ユキムラへの依存を持ってはならない。
GENERIC = [
    "tools/alpha_beta",
    "tools/preset_catalog",
    "tools/preset_training",
    "tools/preset_checkpoint",
    "engine",
]


# {
#   "責務": "汎用の置き場のソースに yukimura の参照が無いことを調べる",
#   "処理": ["置き場の C++ と CMake のファイルを読む", "yukimura を含むファイルを集める"],
#   "引数": {},
#   "戻り値": "参照が無ければ 0、あれば 1"
# }
def main() -> int:
    root = pathlib.Path(__file__).resolve().parents[1]
    found = []
    for directory in GENERIC:
        files = [p for p in (root / directory).rglob("*") if p.suffix in {".hpp", ".cpp", ".txt", ".cmake"}]
        if not files:
            found.append(f"{directory}: 対象のファイルがありません")
        found += [str(p) for p in files if "yukimura" in p.read_text(encoding="utf-8").lower()]
    for item in found:
        print(item, file=sys.stderr)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
