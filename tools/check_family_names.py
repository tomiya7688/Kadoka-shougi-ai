#!/usr/bin/env python3
"""AIファミリー名の対応表を検査する（クラウド用。外部通信なし・標準ライブラリのみ）。

使い方: python3 tools/check_family_names.py [repo_root]
  repo_root 省略時はこのスクリプトの1つ上のディレクトリを対象にする。
  対応表は doc/ai/AI_FAMILY_JAPANESE_MIGRATION_V1.md の「AIファミリー名対応表」節から読む。
検査:
  1. 識別子が ASCII の token（小文字・数字・_ で、英字で始まる）であること（競技個体Registry v1 の family 規則）
  2. README.md に「**英語表示（日本語表示）**」の形で載っていること（日本語正本）
  3. README.en.md に「**英語表示**」の形で載っていること（補助翻訳）
  4. ARCHITECTURE.md の「計画中のファミリー」一覧に「- `識別子`」の行があること
  5. 対応表に、必要な 4 ファミリー（evaluate、evaluate_learning、hyper_fast、super_star）が揃っていること
終了コード: 0=エラーなし / 1=エラーあり / 2=対応表が読めない
"""

# モジュール: AIファミリー名の対応表を読み、README・設計書との一致を検査するCLI。

import re
import sys
from pathlib import Path

TABLE_HEADING = "## AIファミリー名対応表"
TABLE_DOC = "doc/ai/AI_FAMILY_JAPANESE_MIGRATION_V1.md"
ARCHITECTURE_DOC = "doc/architecture/ARCHITECTURE.md"
README_JA = "README.md"
README_EN = "README.en.md"
REQUIRED_IDS = ("evaluate", "evaluate_learning", "hyper_fast", "super_star")
TOKEN_RE = re.compile(r"^[a-z][a-z0-9_]*$")
ROW_RE = re.compile(r"^\|\s*`([^`]+)`\s*\|\s*([^|]+?)\s*\|\s*([^|]+?)\s*\|")


# {
#   責務: [read_table: 対応表の節から、識別子・英語表示・日本語表示の行を読む]
#   処理: [1: 見出しの後の行を順に見る] [2: 次の見出しで止める] [3: 先頭セルが識別子の表行を取り出す]
#   引数: [text: 対応表文書の全文]
#   戻り値: [(識別子, 英語表示, 日本語表示) の一覧。見出しが無ければ None]
#   副作用: [なし]
#   エラー: [なし]
# }
def read_table(text):
    lines = text.splitlines()
    if TABLE_HEADING not in lines:
        return None
    start = lines.index(TABLE_HEADING) + 1
    rows = []
    for line in lines[start:]:
        if line.startswith("## "):
            break
        match = ROW_RE.match(line)
        if match:
            rows.append((match.group(1), match.group(2), match.group(3)))
    return rows


# {
#   責務: [check_names: 対応表と各文書の表記が一致するかを検査する]
#   処理: [1: 対応表を読む] [2: 識別子の形式を確認する] [3: 3つの文書に表記があるか確認する] [4: 必須の4ファミリーが揃うか確認する]
#   引数: [root: リポジトリのルートディレクトリ]
#   戻り値: [エラーメッセージの一覧（空なら問題なし）。対応表が無い時は None]
#   副作用: [ファイルを読むだけで、書き換えない]
#   エラー: [読めないファイルは OSError を送出する]
# }
def check_names(root):
    rows = read_table((root / TABLE_DOC).read_text(encoding="utf-8"))
    if rows is None:
        return None
    readme_ja = (root / README_JA).read_text(encoding="utf-8")
    readme_en = (root / README_EN).read_text(encoding="utf-8")
    architecture = (root / ARCHITECTURE_DOC).read_text(encoding="utf-8")
    architecture_ids = {line.strip()[3:-1] for line in architecture.splitlines()
                        if line.startswith("- `") and line.endswith("`")}

    errors = []
    for ident, en, ja in rows:
        if not TOKEN_RE.match(ident):
            errors.append(f"NAME001 識別子はASCIIのtokenにしてください: {ident}")
        if f"**{en}（{ja}）**" not in readme_ja:
            errors.append(f"NAME002 README.md に **{en}（{ja}）** がありません")
        if f"**{en}**" not in readme_en:
            errors.append(f"NAME003 README.en.md に **{en}** がありません")
        if ident not in architecture_ids:
            errors.append(f"NAME004 ARCHITECTURE.md の計画中のファミリーに {ident} がありません")

    listed = {ident for ident, _, _ in rows}
    for ident in REQUIRED_IDS:
        if ident not in listed:
            errors.append(f"NAME005 対応表に必須の識別子がありません: {ident}")
    return errors


# {
#   責務: [main: コマンドライン引数からリポジトリを決め、名前対応表の検査結果を表示する]
#   処理: [1: 引数を読む] [2: check_names を呼ぶ] [3: 結果を表示して終了コードを返す]
#   引数: [argv: コマンドライン引数（先頭は省く）]
#   戻り値: [終了コード: 0=エラーなし / 1=エラーあり / 2=対応表が読めない]
#   副作用: [標準出力へ結果を出す]
#   エラー: [対応表が無い、またはファイルが読めない時は終了コード2]
# }
def main(argv):
    root = Path(argv[0]) if argv else Path(__file__).resolve().parent.parent
    try:
        errors = check_names(root)
    except OSError as exc:
        print(f"NAME000 文書を読めません: {exc}")
        return 2
    if errors is None:
        print(f"NAME000 対応表の見出しがありません: {TABLE_HEADING}")
        return 2
    for message in errors:
        print(message)
    if errors:
        return 1
    print("AIファミリー名の対応表に問題はありません。")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
