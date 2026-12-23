#!/usr/bin/env python3
"""実装のサブエージェント委譲の仕組み（Issue #169）が規則どおりかを検査する。

責務: 実装担当のエージェント定義（name と model）と、PreToolUse フックの登録（delegate_impl.py と対象ツール）を検査する。
処理: .claude/agents/ の implementer 系 3 件の frontmatter を読み、name と model が基準どおりかを調べる。
      .claude/settings.json の PreToolUse を読み、delegate_impl.py が Edit・Write・NotebookEdit・Agent・Task を覆うかを調べる。
      問題があれば 1 行ずつ理由を出す。
引数: --root 検査するリポジトリのルート（省略時はこのファイルの親の親）。
戻り値: 問題が無ければ 0、あれば 1。読めない場合も 1 を返す。
副作用: 読み取りのみ。
エラー: 定義ファイルや settings.json が無い、JSON が不正な場合は理由を出して 1 を返す。
補足: 基準のモデルは CLAUDE.md の「サブエージェントのモデル配分」に合わせる（implementer は haiku、implementer-sonnet は sonnet、implementer-opus は opus）。
      フックの判定そのもの（拒否の規則）は .claude/hooks/delegate_impl.py と、そのテスト test_delegate_impl.py が担う。
"""

import argparse
import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
# 実装担当の名前と、基準のモデル（CLAUDE.md のモデル配分に合わせる）
EXPECTED_MODELS = {
    "implementer": "haiku",  # 基本の実装担当。通常の実装・修正に使う
    "implementer-sonnet": "sonnet",  # 複雑な設計や判断。haiku が2回失敗した時
    "implementer-opus": "opus",  # 特に専門的な作業。利用者が指示した時だけ
}
# フックが覆うべきツール名（編集の拒否と、サブエージェントのモデル指定の検査）
REQUIRED_MATCHER_TOOLS = ("Edit", "Write", "NotebookEdit", "Agent", "Task")
HOOK_FILE = "delegate_impl.py"


# {
#   "責務": {"read_frontmatter": "エージェント定義の frontmatter を読む"},
#   "処理": ["先頭の --- から次の --- までを取り出す", "字下げのない key: value を辞書にする"],
#   "引数": {"path": "定義ファイルのパス"},
#   "戻り値": {"fields": "frontmatter の項目。無ければ空の辞書"}
# }
def read_frontmatter(path):
    lines = path.read_text(encoding="utf-8-sig").splitlines()
    fields = {}
    if not lines or lines[0].strip() != "---":
        return fields
    for line in lines[1:]:
        if line.strip() == "---":
            break
        if line[:1].isspace() or ":" not in line:
            continue
        key, _, value = line.partition(":")
        fields[key.strip()] = value.strip().strip("\"'").strip()
    return fields


# {
#   "責務": {"check_agents": "実装担当の定義が存在し、name と model が基準どおりかを調べる"},
#   "処理": ["3 件の定義ファイルを順に開く", "無い・読めない場合は問題として記録する", "name が定義名と一致するか調べる", "model が基準と一致するか調べる"],
#   "引数": {"agents_dir": ".claude/agents フォルダのパス"},
#   "戻り値": {"problems": "問題の一覧（文字列）。問題が無ければ空の一覧"}
# }
def check_agents(agents_dir):
    problems = []
    for name, model in EXPECTED_MODELS.items():
        path = agents_dir / f"{name}.md"
        if not path.is_file():
            problems.append(f"定義ファイルがありません: {path}")
            continue
        try:
            fields = read_frontmatter(path)
        except OSError as error:
            problems.append(f"定義ファイルを読めません: {path} ({error})")
            continue
        if fields.get("name") != name:
            problems.append(f"{path.name} の name が {name} ではありません: {fields.get('name')!r}")
        if fields.get("model") != model:
            problems.append(f"{path.name} の model が {model} ではありません: {fields.get('model')!r}")
    return problems


# {
#   "責務": {"check_hook_registration": "delegate_impl.py が PreToolUse に登録され、必要なツールを覆うかを調べる"},
#   "処理": ["settings.json を読む", "PreToolUse の各項目から delegate_impl.py を含む command を探す", "matcher を | で分け、必要なツールがすべて含まれるかを調べる"],
#   "引数": {"settings_path": ".claude/settings.json のパス"},
#   "戻り値": {"problems": "問題の一覧（文字列）。問題が無ければ空の一覧"}
# }
def check_hook_registration(settings_path):
    try:
        settings = json.loads(settings_path.read_text(encoding="utf-8-sig"))
    except (OSError, json.JSONDecodeError) as error:
        return [f"settings.json を読めません: {settings_path} ({error})"]
    entries = settings.get("hooks", {}).get("PreToolUse", [])
    matched = [entry for entry in entries if HOOK_FILE in json.dumps(entry, ensure_ascii=False)]
    if not matched:
        return [f"PreToolUse に {HOOK_FILE} が登録されていません"]
    covered = set()
    for entry in matched:
        covered.update(str(entry.get("matcher", "")).split("|"))
    missing = [tool for tool in REQUIRED_MATCHER_TOOLS if tool not in covered]
    if missing:
        return [f"{HOOK_FILE} の matcher に次のツールがありません: {', '.join(missing)}"]
    return []


# {
#   "責務": {"main": "引数のリポジトリを検査し、問題があれば理由を出して終了コードを決める"},
#   "処理": ["--root を解決する", "エージェント定義を検査する", "フック登録を検査する", "問題の一覧を表示する"],
#   "引数": {},
#   "戻り値": {"exit_code": "0: 問題なし、1: 問題あり"},
#   "副作用": {"stdout": "問題があれば理由を1行ずつ、無ければ確認した件数を表示する"}
# }
def main():
    parser = argparse.ArgumentParser(description="実装のサブエージェント委譲の仕組みを検査する")
    parser.add_argument("--root", type=Path, default=REPO_ROOT, help="検査するリポジトリのルート")
    args = parser.parse_args()
    root = args.root.resolve()
    problems = check_agents(root / ".claude" / "agents")
    problems += check_hook_registration(root / ".claude" / "settings.json")
    for problem in problems:
        print(f"NG: {problem}")
    if problems:
        return 1
    print(f"OK: 実装担当の定義 {len(EXPECTED_MODELS)} 件と、フックの登録を確認しました")
    return 0


if __name__ == "__main__":
    sys.exit(main())
