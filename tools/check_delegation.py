#!/usr/bin/env python3
# {
#   "責務": {"check_delegation.py": "実装をサブエージェントに任せる仕組みの設定（フックの登録、担当の定義、AGENTS.md の記述）が揃っているかを検査する"},
#   "処理": [
#     "settings.json を読み、delegate_impl.py の PreToolUse 登録と対象ツール（Edit・Write・NotebookEdit・Agent・Task）を確かめる",
#     "担当の定義 implementer・implementer-sonnet・implementer-opus の frontmatter を読み、name と model が想定どおりかを確かめる",
#     "AGENTS.md に3つの担当名が書かれているかを確かめる",
#     "問題がなければ件数を表示して終了コード0、問題があれば理由を1行ずつ表示して終了コード1を返す"
#   ],
#   "引数": {"root": "検査するリポジトリの根フォルダ（省略時はこのファイルの2つ上）"},
#   "戻り値": {"exit_code": "0: 問題なし、1: 問題あり"},
#   "エラー": {"JSON": "settings.json が JSON として読めない時は問題として報告する", "OSError": "読めないファイルは問題として報告する"},
#   "補足": ["標準ライブラリのみを使う", "読み取りだけを行い、ファイルは変更しない", "担当の model の対応は CLAUDE.md の「サブエージェントのモデル配分」に従う"]
# }
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

HOOK_NAME = "delegate_impl.py"
REQUIRED_TOOLS = ("Edit", "Write", "NotebookEdit", "Agent", "Task")
EXPECTED_AGENTS = {
    "implementer": "haiku",
    "implementer-sonnet": "sonnet",
    "implementer-opus": "opus",
}
SETTINGS_PATH = Path(".claude/settings.json")
AGENT_DIR = Path(".claude/agents")
AGENTS_DOC = Path("AGENTS.md")
DEFAULT_ROOT = Path(__file__).resolve().parents[1]


# {
#   "責務": {"read_frontmatter": "エージェント定義の frontmatter を項目の辞書にする"},
#   "処理": ["先頭の --- から次の --- までを取り出す", "字下げのない key: value を辞書にする"],
#   "引数": {"text": "定義ファイルの本文"},
#   "戻り値": {"fields": "frontmatter の項目。無ければ空の辞書"}
# }
def read_frontmatter(text: str) -> dict[str, str]:
    lines = text.splitlines()
    fields: dict[str, str] = {}
    if not lines or lines[0].strip() != "---":
        return fields
    for line in lines[1:]:
        if line.strip() == "---":
            break
        match = re.match(r"([A-Za-z][\w-]*)\s*:(.*)$", line)
        if match:
            fields[match.group(1)] = match.group(2).strip().strip("\"'").strip()
    return fields


# {
#   "責務": {"check_settings": "settings.json に delegate_impl.py の PreToolUse 登録があるかを確かめる"},
#   "処理": ["JSON として読む", "command に delegate_impl.py を含む PreToolUse の項目を探す", "その matcher に対象ツールが全て含まれるかを調べる"],
#   "引数": {"text": "settings.json の本文"},
#   "戻り値": {"problems": "見つかった問題の一覧。問題が無ければ空の一覧"}
# }
def check_settings(text: str) -> list[str]:
    try:
        data = json.loads(text)
    except json.JSONDecodeError as error:
        return [f"{SETTINGS_PATH}: JSON として読めません（{error.msg}）"]
    hooks = data.get("hooks") if isinstance(data, dict) else None
    entries = hooks.get("PreToolUse", []) if isinstance(hooks, dict) else []
    for entry in entries if isinstance(entries, list) else []:
        commands = [str(hook.get("command", "")) for hook in entry.get("hooks", []) if isinstance(hook, dict)]
        if not any(HOOK_NAME in command for command in commands):
            continue
        matcher = set(str(entry.get("matcher", "")).split("|"))
        return [f"{SETTINGS_PATH}: {HOOK_NAME} の matcher に {tool} がありません" for tool in REQUIRED_TOOLS if tool not in matcher]
    return [f"{SETTINGS_PATH}: PreToolUse に {HOOK_NAME} の登録がありません"]


# {
#   "責務": {"check_agent_definitions": "担当の定義の name と model が想定どおりかを確かめる"},
#   "処理": ["担当ごとに定義ファイルを読む", "frontmatter の name がファイル名と一致するかを調べる", "model が想定の値かを調べる"],
#   "引数": {"root": "リポジトリの根フォルダ"},
#   "戻り値": {"problems": "見つかった問題の一覧。問題が無ければ空の一覧"}
# }
def check_agent_definitions(root: Path) -> list[str]:
    problems: list[str] = []
    for name, model in EXPECTED_AGENTS.items():
        path = root / AGENT_DIR / f"{name}.md"
        if not path.is_file():
            problems.append(f"{AGENT_DIR / name}.md: 担当の定義がありません")
            continue
        fields = read_frontmatter(path.read_text(encoding="utf-8-sig", errors="replace"))
        if fields.get("name") != name:
            problems.append(f"{AGENT_DIR / name}.md: name が {name} ではありません")
        if fields.get("model") != model:
            problems.append(f"{AGENT_DIR / name}.md: model が {model} ではありません")
    return problems


# {
#   "責務": {"check_agents_doc": "AGENTS.md に3つの担当名が書かれているかを確かめる"},
#   "処理": ["担当名をバッククォート付きで探す", "無い担当名を問題として集める"],
#   "引数": {"text": "AGENTS.md の本文"},
#   "戻り値": {"problems": "見つかった問題の一覧。問題が無ければ空の一覧"}
# }
def check_agents_doc(text: str) -> list[str]:
    return [f"{AGENTS_DOC}: 担当 `{name}` が書かれていません" for name in EXPECTED_AGENTS if f"`{name}`" not in text]


# {
#   "責務": {"check_delegation": "実装をサブエージェントに任せる仕組みの設定を全て検査する"},
#   "処理": ["settings.json の登録を検査する", "担当の定義を検査する", "AGENTS.md の記述を検査する", "読めないファイルは問題として集める"],
#   "引数": {"root": "リポジトリの根フォルダ"},
#   "戻り値": {"problems": "見つかった問題の一覧。問題が無ければ空の一覧"}
# }
def check_delegation(root: Path) -> list[str]:
    problems: list[str] = []
    try:
        problems += check_settings((root / SETTINGS_PATH).read_text(encoding="utf-8"))
    except OSError as error:
        problems.append(f"{SETTINGS_PATH}: 読めません（{error.strerror}）")
    problems += check_agent_definitions(root)
    try:
        problems += check_agents_doc((root / AGENTS_DOC).read_text(encoding="utf-8"))
    except OSError as error:
        problems.append(f"{AGENTS_DOC}: 読めません（{error.strerror}）")
    return problems


# {
#   "責務": {"main": "引数の根フォルダを検査し、結果を表示して終了コードを返す"},
#   "処理": ["引数があれば根フォルダに使い、無ければ既定の根を使う", "問題を1行ずつ表示する", "問題の有無で終了コードを決める"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv[1:]）"},
#   "戻り値": {"exit_code": "0: 問題なし、1: 問題あり"},
#   "副作用": {"stdout": "結果を表示する"}
# }
def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    root = Path(args[0]) if args else DEFAULT_ROOT
    problems = check_delegation(root)
    for problem in problems:
        print(f"NG: {problem}")
    if problems:
        return 1
    print(f"OK: 実装の委譲の設定を確認しました（担当 {len(EXPECTED_AGENTS)} 件、フック登録 1 件）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
