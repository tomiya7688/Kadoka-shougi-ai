#!/usr/bin/env python3
"""native の対局・探索経路が外部プロセス通信に依存しないことを検査する。"""
import pathlib
import re
import sys

PROCESS_INCLUDE = re.compile(r'#\s*include\s*[<"][^>"]*(persistent_process|process_player|process_ai_backend)')


# {
#   "責務": "Core（engine）と native の対局経路にプロセス通信の include が無いことを確かめる",
#   "処理": "対象の C++ ソースを走査し、違反を表示する",
#   "引数": {"argv[1]": "リポジトリのルート"},
#   "戻り値": "0=違反なし、1=違反あり、または対象が見つからない"
# }
def main():
    root = pathlib.Path(sys.argv[1])
    targets = [path for path in (root / "engine").rglob("*") if path.suffix in (".cpp", ".hpp")]
    for name in ("turn_runner", "headless_match", "ai_backend", "player_api", "match_clock"):
        targets.append(root / "runtime" / "src" / f"{name}.cpp")
        targets.append(root / "runtime" / "include" / "kadoka" / "runtime" / f"{name}.hpp")
    if not (root / "engine").is_dir():
        print("engine directory is missing")
        return 1
    violations = [str(path) for path in targets
                  if path.is_file() and PROCESS_INCLUDE.search(path.read_text(encoding="utf-8"))]
    for path in violations:
        print(f"process dependency in native path: {path}")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
