#!/usr/bin/env python3
"""横展開Review記録（JSON）の必須項目と値を検査する CLI。標準ライブラリのみ・外部通信なし。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# 記録の必須の文字列項目。空、または雛形の角括弧のままなら不備にする。
REQUIRED_TEXT_FIELDS = (
    "record_id",
    "method_name",
    "source",
    "target_issue",
    "applicability",
    "expected_benefit",
    "cost",
    "game_specific_constraints",
    "adopt_reject_reason",
)
# 必須の列挙項目。
TARGET_GAMES = ("Othello", "Tetris")
DECISIONS = ("採用", "不採用", "保留")
LICENSE_STATUSES = ("確認済み", "未確認", "矛盾")
# license オブジェクトの必須項目。
LICENSE_FIELDS = ("scope", "basis", "status")
# 記録の全必須項目（列挙項目と license を含む）。
REQUIRED_FIELDS = REQUIRED_TEXT_FIELDS + ("target_game", "license", "decision")
# 終了コード。
EXIT_OK = 0
EXIT_INVALID = 1
EXIT_UNREADABLE = 2


# {
#   "責務": {"is_unfilled": "文字列が空、または雛形の角括弧のままかを判定する"},
#   "処理": ["前後の空白を除いて空か見る", "角括弧で囲まれた雛形のままか見る"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"unfilled": "未記入なら True"},
#   "エラー": {}
# }
def is_unfilled(value: str) -> bool:
    text = value.strip()
    if not text:
        return True
    return text.startswith("[") and text.endswith("]")


# {
#   "責務": {"check_license": "license オブジェクトの項目と確認状態を検査する"},
#   "処理": ["オブジェクトか見る", "必須項目が揃い、文字列が未記入でないか見る", "status が許可された値か見る"],
#   "引数": {"license": "記録の license の値", "errors": "不備を追加する一覧"},
#   "戻り値": {"status": "検査に使えた status（不備があれば None）"},
#   "エラー": {}
# }
def check_license(license_value, errors: list[str]):
    if not isinstance(license_value, dict):
        errors.append("license がオブジェクトではありません")
        return None
    for key in LICENSE_FIELDS:
        if key not in license_value:
            errors.append(f"license.{key} がありません")
            continue
        value = license_value[key]
        if key == "status":
            continue
        if not isinstance(value, str) or is_unfilled(value):
            errors.append(f"license.{key} が未記入です")
    for key in license_value:
        if key not in LICENSE_FIELDS:
            errors.append(f"license に許可されていない項目があります: {key}")
    status = license_value.get("status")
    if status not in LICENSE_STATUSES:
        errors.append(f"license.status は {', '.join(LICENSE_STATUSES)} のいずれかにしてください")
        return None
    return status


# {
#   "責務": {"validate_record": "横展開Review記録の必須項目・値・採否とライセンスの整合を検査する"},
#   "処理": ["最上位がオブジェクトか見る", "必須項目の欠落と余分な項目を見る", "文字列項目の未記入を見る", "target_game と decision の許可された値か見る", "採用なら license.status が確認済みか見る"],
#   "引数": {"record": "json.load で読んだ記録"},
#   "戻り値": {"errors": "不備の説明文の一覧（空なら合格）"},
#   "エラー": {}
# }
def validate_record(record) -> list[str]:
    if not isinstance(record, dict):
        return ["記録の最上位がオブジェクトではありません"]
    errors: list[str] = []
    for key in REQUIRED_FIELDS:
        if key not in record:
            errors.append(f"必須項目がありません: {key}")
    for key in record:
        if key not in REQUIRED_FIELDS:
            errors.append(f"許可されていない項目があります: {key}")
    for key in REQUIRED_TEXT_FIELDS:
        value = record.get(key)
        if key not in record:
            continue
        if not isinstance(value, str) or is_unfilled(value):
            errors.append(f"{key} が未記入です")
    if "target_game" in record and record["target_game"] not in TARGET_GAMES:
        errors.append(f"target_game は {', '.join(TARGET_GAMES)} のいずれかにしてください")
    status = None
    if "license" in record:
        status = check_license(record["license"], errors)
    if "decision" in record:
        decision = record["decision"]
        if decision not in DECISIONS:
            errors.append(f"decision は {', '.join(DECISIONS)} のいずれかにしてください")
        elif decision == "採用" and status != "確認済み":
            errors.append("decision が採用のときは license.status を確認済みにしてください")
    return errors


# {
#   "責務": {"check_file": "記録ファイルを読み、検査結果を求める"},
#   "処理": ["ファイルを UTF-8 の JSON として読む", "validate_record で検査する"],
#   "引数": {"path": "記録ファイルのパス"},
#   "戻り値": {"errors": "不備の説明文の一覧（空なら合格）"},
#   "エラー": {"OSError": "読み込みに失敗したとき呼び出し元が扱う", "ValueError": "JSON として読めないとき呼び出し元が扱う"}
# }
def check_file(path: Path) -> list[str]:
    with open(path, encoding="utf-8") as f:
        record = json.load(f)
    return validate_record(record)


# {
#   "責務": {"main": "記録ファイルを順に検査し、結果を表示して終了コードを返す"},
#   "処理": ["引数のファイルを順に検査する", "不備を表示する", "読めないファイルは終了コード2にする", "すべて合格なら0、不備があれば1を返す"],
#   "引数": {"argv": "コマンドライン引数の一覧（None なら sys.argv）"},
#   "戻り値": {"exit_code": "0 は合格、1 は不備あり、2 は読めないファイルあり"},
#   "副作用": {"標準出力・標準エラー": "検査結果と不備を表示する"},
#   "エラー": {}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="横展開Review記録（JSON）の必須項目と値を検査します。")
    parser.add_argument("records", nargs="+", help="検査する記録ファイル")
    args = parser.parse_args(argv)
    code = EXIT_OK
    for name in args.records:
        path = Path(name)
        try:
            errors = check_file(path)
        except (OSError, ValueError) as error:
            print(f"読めません: {path} ({error})", file=sys.stderr)
            code = max(code, EXIT_UNREADABLE)
            continue
        if errors:
            print(f"不備があります: {path}")
            for message in errors:
                print(f"  - {message}")
            code = max(code, EXIT_INVALID)
        else:
            print(f"合格: {path}")
    return code


if __name__ == "__main__":
    sys.exit(main())
