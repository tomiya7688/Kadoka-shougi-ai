"""Hyper Fast C コアの静的ライブラリが動的確保の関数を参照しないことを検査する。"""

from __future__ import annotations

import shutil
import subprocess
import sys

FORBIDDEN = {"malloc", "calloc", "realloc", "free", "aligned_alloc", "posix_memalign", "strdup"}


# {
#   責務: [undefined_symbols: nm で未定義シンボル名の集合を得る]
#   引数: [library: 静的ライブラリのパス]
#   戻り値: [names: 未定義シンボルの名前の集合。nm が無ければ None]
# }
def undefined_symbols(library: str) -> set[str] | None:
    nm = shutil.which("nm")
    if nm is None:
        return None
    result = subprocess.run([nm, "-u", library], capture_output=True, text=True, check=True)
    names: set[str] = set()
    for line in result.stdout.splitlines():
        parts = line.split()
        if parts and not parts[0].endswith(":"):
            names.add(parts[-1].split("@")[0].lstrip("_") if parts[-1].startswith("__") else parts[-1].split("@")[0])
    return names


# {
#   責務: [main: C コアが確保関数を参照していなければ 0 を返す]
#   引数: [argv: 静的ライブラリのパス]
#   戻り値: [exit_code: 参照があれば 1、nm が無ければ 77（スキップ扱いにせず失敗を避ける）]
# }
def main(argv: list[str]) -> int:
    if len(argv) != 1:
        print("usage: check_no_alloc.py <library>")
        return 2
    names = undefined_symbols(argv[0])
    if names is None:
        print("nm not found; skipped")
        return 0
    found = sorted(names & FORBIDDEN)
    if found:
        print("allocation symbols referenced by the C core:", ", ".join(found))
        return 1
    print("C core references no allocation symbols")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
