#!/usr/bin/env python3
# {
#   責務: [check_preset_techniques: 全手法カタログ（Preset Technique 一覧）の JSON と、CLI の内蔵 Preset・日本語カタログ文書の整合を検査する]
#   処理: [1: カタログ JSON の schema・版・各手法の項目を検査する] [2: 登録済み（registered）の ID が CLI の内蔵 Preset と一致するかを見る] [3: 未実装（pending）に依存先と Issue 番号があるかを見る] [4: 日本語カタログ文書に全 ID と全手法名が書かれているかを見る]
#   引数: [--catalog: カタログ JSON のパス] [--cli: 内蔵 Preset を定義する preset_cli.cpp のパス] [--doc: 日本語カタログ文書のパス]
#   戻り値: [終了コード: 問題なしは0、問題ありは1、読めない時は2]
#   副作用: [ファイルを読むだけで変更しない]
#   エラー: [JSON が壊れている、ファイルが無い時は終了コード2]
# }
import argparse
import json
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
DEFAULT_CATALOG = REPO / "doc" / "ai" / "preset_technique_catalog_v1.json"
DEFAULT_CLI = REPO / "tools" / "preset_catalog" / "cli" / "preset_cli.cpp"
DEFAULT_DOC = REPO / "doc" / "ai" / "PRESET_TECHNIQUE_CATALOG_V1.md"

SCHEMA = "kadoka.preset_technique_catalog"
SCHEMA_VERSION = 1
ID_PATTERN = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*$")
ISSUE_PATTERN = re.compile(r"^#\d+$")
CLI_ID_PATTERN = re.compile(r'\.id = "([^"]+)"')
STATUSES = ("registered", "pending")
DEPENDENCIES = ("Core", "対局評価", "学習")

# 依頼（Issue #302）の本文に挙がっている手法名。欠けると問題になる。
REQUIRED_NAMES = (
    "Alpha-Beta",
    "MCTS / PUCT",
    "MuZero / World Model",
    "CFR / Deep CFR",
    "TD / Policy-Value",
    "NNUE",
    "Transformer",
    "Distillation",
    "Quality-Diversity",
    "confidence routing",
)


# {
#   責務: [load_json: カタログ JSON を読み、辞書として返す]
#   引数: [path: 読む JSON のパス]
#   戻り値: [カタログの辞書]
#   副作用: [ファイルを読む]
#   エラー: [JSON が壊れていると json.JSONDecodeError。ファイルが無いと OSError]
# }
def load_json(path: Path) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


# {
#   責務: [load_builtin_ids: CLI の内蔵 Preset（登録済みの ID）を preset_cli.cpp から集める]
#   引数: [cli_path: preset_cli.cpp のパス]
#   戻り値: [内蔵 Preset の ID の集合]
#   副作用: [ファイルを読む]
#   エラー: [ファイルが無いと OSError]
# }
def load_builtin_ids(cli_path: Path) -> set[str]:
    return set(CLI_ID_PATTERN.findall(cli_path.read_text(encoding="utf-8")))


# {
#   責務: [check_entry: 1 件の手法の項目（ID・名前・状態・依存・Issue）を検査する]
#   引数: [entry: 手法 1 件の辞書] [seen: 既出の ID の集合（重複検出に使い、更新する）]
#   戻り値: [問題の文字列の一覧]
#   副作用: [seen に ID を追加する]
#   エラー: [問題は戻り値で返し、例外は出さない]
# }
def check_entry(entry: dict, seen: set[str]) -> list[str]:
    problems: list[str] = []
    tech_id = entry.get("id")
    if not isinstance(tech_id, str) or not ID_PATTERN.match(tech_id):
        return [f"ID が英小文字・数字・ハイフンの形式ではありません: {tech_id!r}"]
    if tech_id in seen:
        problems.append(f"ID が重複しています: {tech_id}")
    seen.add(tech_id)
    if not isinstance(entry.get("name"), str) or not entry["name"].strip():
        problems.append(f"{tech_id}: name が空です")
    if not isinstance(entry.get("family"), str) or not entry["family"].strip():
        problems.append(f"{tech_id}: family が空です")
    status = entry.get("status")
    if status not in STATUSES:
        problems.append(f"{tech_id}: status は registered か pending のみです: {status!r}")
    depends = entry.get("depends_on")
    if not isinstance(depends, list) or any(d not in DEPENDENCIES for d in depends):
        problems.append(f"{tech_id}: depends_on は {DEPENDENCIES} の一覧です: {depends!r}")
        depends = []
    if status == "pending" and not depends:
        problems.append(f"{tech_id}: 未実装（pending）には依存先が必要です")
    if status == "registered" and depends:
        problems.append(f"{tech_id}: 登録済み（registered）には依存先を書けません")
    issue = entry.get("issue")
    if not isinstance(issue, str) or not ISSUE_PATTERN.match(issue):
        problems.append(f"{tech_id}: issue は #数字 の形式が必要です: {issue!r}")
    return problems


# {
#   責務: [validate: カタログ・内蔵 Preset・文書の整合を検査し、問題の一覧を返す]
#   引数: [catalog: カタログ JSON の辞書] [builtin_ids: CLI の内蔵 Preset の ID の集合] [doc_text: 日本語カタログ文書の本文]
#   戻り値: [問題の文字列の一覧（空なら問題なし）]
#   副作用: [なし]
#   エラー: [問題は戻り値で返し、例外は出さない]
# }
def validate(catalog: dict, builtin_ids: set[str], doc_text: str) -> list[str]:
    problems: list[str] = []
    if catalog.get("schema") != SCHEMA:
        problems.append(f"schema が {SCHEMA} ではありません: {catalog.get('schema')!r}")
    if catalog.get("schema_version") != SCHEMA_VERSION:
        problems.append(f"schema_version は {SCHEMA_VERSION} のみです: {catalog.get('schema_version')!r}")
    techniques = catalog.get("techniques")
    if not isinstance(techniques, list) or not techniques:
        return problems + ["techniques は 1 件以上の一覧である必要があります"]

    seen: set[str] = set()
    names: set[str] = set()
    registered: set[str] = set()
    for entry in techniques:
        if not isinstance(entry, dict):
            problems.append(f"手法の項目が辞書ではありません: {entry!r}")
            continue
        problems.extend(check_entry(entry, seen))
        name = entry.get("name")
        if isinstance(name, str):
            names.add(name)
        if entry.get("status") == "registered" and isinstance(entry.get("id"), str):
            registered.add(entry["id"])

    for required in REQUIRED_NAMES:
        if required not in names:
            problems.append(f"Issue #302 の手法名が一覧にありません: {required}")

    if registered != builtin_ids:
        only_catalog = sorted(registered - builtin_ids)
        only_cli = sorted(builtin_ids - registered)
        problems.append(
            f"登録済みの手法と CLI の内蔵 Preset が一致しません（一覧のみ: {only_catalog}、CLI のみ: {only_cli}）"
        )

    for entry in techniques:
        if not isinstance(entry, dict):
            continue
        tech_id = entry.get("id")
        name = entry.get("name")
        if isinstance(tech_id, str) and tech_id not in doc_text:
            problems.append(f"カタログ文書に ID が書かれていません: {tech_id}")
        if isinstance(name, str) and name not in doc_text:
            problems.append(f"カタログ文書に手法名が書かれていません: {name}")
    return problems


# {
#   責務: [main: 引数を読み、カタログ・内蔵 Preset・文書の整合を検査して終了コードを返す]
#   引数: [argv: コマンドライン引数（省略時は sys.argv）]
#   戻り値: [終了コード: 問題なしは0、問題ありは1、読めない時は2]
#   副作用: [結果を標準出力へ書く]
#   エラー: [読めないファイルや壊れた JSON は終了コード2で報告する]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="全手法カタログの整合を検査する")
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--cli", type=Path, default=DEFAULT_CLI)
    parser.add_argument("--doc", type=Path, default=DEFAULT_DOC)
    args = parser.parse_args(argv)
    try:
        catalog = load_json(args.catalog)
        builtin_ids = load_builtin_ids(args.cli)
        doc_text = args.doc.read_text(encoding="utf-8")
    except (OSError, json.JSONDecodeError) as error:
        print(f"全手法カタログ検査: 読み込みに失敗しました: {error}", file=sys.stderr)
        return 2
    problems = validate(catalog, builtin_ids, doc_text)
    if problems:
        print("全手法カタログ検査: 失敗")
        for problem in problems:
            print(f"  - {problem}")
        return 1
    print(f"全手法カタログ検査: 成功（手法 {len(catalog['techniques'])} 件、登録済み {len(builtin_ids)} 件）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
