#!/usr/bin/env python3
"""手法移植の出典・ライセンス記録（METHOD_PORTING_PROVENANCE.md）の形式を検査する（標準ライブラリのみ・外部通信なし）。

使い方: python3 tools/method_porting/check_method_porting.py [記録文書のパス ...]
  パス省略時は doc/architecture/METHOD_PORTING_PROVENANCE.md を対象にする。
検査:
  - 記録テンプレートの項目が RECORD_FIELDS と一致すること（MPR001）
  - 記入例が1件以上あり、各例が全項目を持つこと（MPR002, MPR101, MPR102）
  - 各項目が空でなく、角括弧のまま残ったテンプレートの値でないこと（MPR103, MPR104）
  - 判断状態が 採用・不採用・保留 のいずれかであること（MPR105）
  - 「採用」は利用条件が未確認でなく、実装・検証証跡があること（MPR106, MPR107）
  - 「採用」は不変の参照に40桁のcommit SHA・release・論文版のいずれかがあること（MPR108）
終了コード: 0 は全件合格、1 は検査失敗、2 は引数の誤り。
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DOC = REPO_ROOT / "doc" / "architecture" / "METHOD_PORTING_PROVENANCE.md"

# 記録テンプレートの項目名（文書の表の左列と同じ順）。文書との一致を検査する。
RECORD_FIELDS = (
    "記録日・記録者",
    "判断状態",
    "移植元プロジェクト",
    "出典",
    "不変の参照",
    "確認日・取得物hash",
    "手法名・要約",
    "対象プロジェクト・ゲーム",
    "対象側追跡Issue",
    "ライセンス対象",
    "ライセンス・根拠",
    "必要な帰属・通知・再配布条件",
    "適用可能性",
    "期待する効果",
    "計算・保守コスト",
    "ゲーム固有の変更",
    "決定性・seed条件",
    "判断理由",
    "実装・検証証跡",
)

# 判断状態の許容値。
DECISION_STATES = ("採用", "不採用", "保留")
# 該当しない項目に書く語。
NOT_APPLICABLE = "該当なし"

# 記録の見出し「### record_id [手法名]」（手法名は省略可）。
_RECORD_HEADING = re.compile(r"^### ([a-z0-9][a-z0-9_-]*)(?: .+)?$")
# 角括弧のまま残ったテンプレートの値。
_PLACEHOLDER = re.compile(r"^\[.*\]$")
# 不変の参照として認める40桁のcommit SHA（設計書の「不変の参照」の規則。Issue #60）。
_COMMIT_SHA = re.compile(r"\b[0-9a-f]{40}\b")
# 不変の参照として認める release・論文版の識別子（設計書の「不変の参照」の規則。Issue #60）。
_RELEASE_REF = re.compile(r"\b(?:release|tag)\b|論文版|リリース", re.IGNORECASE)
# 表の区切り行。
_SEPARATOR_CELL = re.compile(r"^:?-+:?$")


# {
#   "責務": {"_section_lines": "見出し「## title」の直後から次の「## 」見出しまでの行を返す"},
#   "処理": ["見出し行を探す", "次の「## 」見出しの直前までを切り出す"],
#   "引数": {"lines": "文書の行のリスト", "title": "見出しの文字列（## の後ろ）"},
#   "戻り値": {"list[str]": "見出しの下の行。見出しが無ければ空のリスト"},
#   "補足": ["### の小見出しは区切りにしない"]
# }
def _section_lines(lines: list[str], title: str) -> list[str]:
    """見出しの下の行を返す。"""
    start = None
    for index, line in enumerate(lines):
        if line.strip() == f"## {title}":
            start = index + 1
            break
    if start is None:
        return []
    end = len(lines)
    for index in range(start, len(lines)):
        if lines[index].startswith("## "):
            end = index
            break
    return lines[start:end]


# {
#   "責務": {"_table_rows": "2列の表の行を（左列, 右列）の組にする"},
#   "処理": ["「|」で区切ったセルを取り出す", "2列でない行と区切り行を除く", "見出し行「項目」を除く"],
#   "引数": {"lines": "表を含む行のリスト"},
#   "戻り値": {"list[tuple[str, str]]": "表の（項目, 記録）の組の並び"},
#   "補足": ["セル内の「|」は扱わない（記録の表に使わない）"]
# }
def _table_rows(lines: list[str]) -> list[tuple[str, str]]:
    """2列の表から（項目, 記録）の組を取り出す。"""
    rows: list[tuple[str, str]] = []
    for line in lines:
        stripped = line.strip()
        if not stripped.startswith("|"):
            continue
        cells = [cell.strip() for cell in stripped.strip("|").split("|")]
        if len(cells) != 2:
            continue
        if all(_SEPARATOR_CELL.match(cell) for cell in cells):
            continue
        if cells == ["項目", "記録"]:
            continue
        rows.append((cells[0], cells[1]))
    return rows


# {
#   "責務": {"template_fields": "記録テンプレートの表から項目名の並びを取り出す"},
#   "処理": ["「## 記録テンプレート」の節を切り出す", "表の左列を項目名として返す"],
#   "引数": {"text": "記録文書の全文"},
#   "戻り値": {"list[str]": "テンプレートの項目名の並び。節か表が無ければ空のリスト"},
#   "補足": ["判断の基準など他の節の表は対象にしない"]
# }
def template_fields(text: str) -> list[str]:
    """テンプレートの項目名の並びを返す。"""
    lines = _section_lines(text.splitlines(), "記録テンプレート")
    return [field for field, _ in _table_rows(lines)]


# {
#   "責務": {"parse_records": "記入例の節から記録ごとの項目の辞書を作る"},
#   "処理": ["「## 記入例」の節を切り出す", "「### record_id」の見出しごとに表を読む"],
#   "引数": {"text": "記録文書の全文"},
#   "戻り値": {"dict[str, dict[str, str]]": "record_id から（項目名 → 記録）の辞書。出現順を保つ"},
#   "補足": ["見出しが record_id の形でない小見出しは無視する"]
# }
def parse_records(text: str) -> dict[str, dict[str, str]]:
    """記入例の記録を record_id ごとに返す。"""
    records: dict[str, dict[str, str]] = {}
    current: str | None = None
    body: list[str] = []
    for line in _section_lines(text.splitlines(), "記入例") + ["## end"]:
        match = _RECORD_HEADING.match(line)
        if match or line.startswith("## "):
            if current is not None:
                records[current] = dict(_table_rows(body))
            current = match.group(1) if match else None
            body = []
            continue
        if current is not None:
            body.append(line)
    return records


# {
#   "責務": {"validate_text": "文書全文の記録形式を検査し、違反の一覧を返す"},
#   "処理": ["テンプレート項目と RECORD_FIELDS を比べる", "各記録の項目・値・判断状態を検査する"],
#   "引数": {"text": "記録文書の全文", "label": "エラー表示用のパス"},
#   "戻り値": {"list[str]": "違反の説明の並び。空なら合格"},
#   "補足": ["採用の証跡検査は判断の基準（記録ルール）に合わせる"]
# }
def validate_text(text: str, label: str) -> list[str]:
    """記録文書の形式違反を列挙する。"""
    errors: list[str] = []
    fields = template_fields(text)
    if list(fields) != list(RECORD_FIELDS):
        errors.append(f"{label}: MPR001 テンプレートの項目が RECORD_FIELDS と一致しません")

    records = parse_records(text)
    if not records:
        errors.append(f"{label}: MPR002 記入例が1件もありません")

    for record_id, values in records.items():
        prefix = f"{label}: {record_id}"
        for field in RECORD_FIELDS:
            if field not in values:
                errors.append(f"{prefix}: MPR101 項目がありません: {field}")
        for field in values:
            if field not in RECORD_FIELDS:
                errors.append(f"{prefix}: MPR102 未知の項目です: {field}")
        for field in RECORD_FIELDS:
            value = values.get(field)
            if value is None:
                continue
            if value == "":
                errors.append(f"{prefix}: MPR103 空の項目です: {field}")
            elif _PLACEHOLDER.match(value):
                errors.append(f"{prefix}: MPR104 角括弧のまま残った値があります: {field}")

        state = values.get("判断状態", "")
        if state and state not in DECISION_STATES:
            errors.append(f"{prefix}: MPR105 判断状態は採用・不採用・保留のいずれかです: {state}")
        if state == "採用":
            if "未確認" in values.get("ライセンス・根拠", "") or "不明" in values.get("ライセンス・根拠", ""):
                errors.append(f"{prefix}: MPR106 採用には利用条件の確認が必要です（未確認・不明は保留）")
            evidence = values.get("実装・検証証跡", "")
            if evidence in ("", NOT_APPLICABLE):
                errors.append(f"{prefix}: MPR107 採用には実装・検証証跡のリンクが必要です")
            reference = values.get("不変の参照", "")
            if not (_COMMIT_SHA.search(reference) or _RELEASE_REF.search(reference)):
                errors.append(f"{prefix}: MPR108 採用には不変の参照（40桁のcommit SHA、release、論文版）が必要です")
    return errors


# {
#   "責務": {"main": "コマンドライン引数の記録文書を検査し、終了コードを返す"},
#   "処理": ["引数が無ければ既定の文書を対象にする", "読めない文書は MPR000 として報告する", "違反を標準エラーへ出す"],
#   "引数": {"argv": "検査する文書のパスの並び（省略時は sys.argv）"},
#   "戻り値": {"int": "0 は全件合格、1 は検査失敗"},
#   "副作用": ["標準出力と標準エラーへ結果を書く"],
#   "エラー": {"OSError": "文書を読めない場合は MPR000 として 1 を返す"}
# }
def main(argv: list[str] | None = None) -> int:
    """記録文書の検査を実行する。"""
    args = sys.argv[1:] if argv is None else argv
    paths = [Path(arg) for arg in args] or [DEFAULT_DOC]
    failed = False
    for path in paths:
        try:
            text = path.read_text(encoding="utf-8")
        except OSError as exc:
            print(f"{path}: MPR000 読めません: {exc}", file=sys.stderr)
            failed = True
            continue
        errors = validate_text(text, str(path))
        for error in errors:
            print(error, file=sys.stderr)
        if errors:
            failed = True
        else:
            print(f"{path}: OK（記録 {len(parse_records(text))} 件）")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
