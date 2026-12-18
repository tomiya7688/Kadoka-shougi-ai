#!/usr/bin/env python3
"""雪の村の死神ユキムラ（Issue #305）の公式 AI manifest を作り、検査する CLI（完了条件「公式 AI manifest」）。"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from pathlib import Path

SCHEMA = "kadoka.yuki_manifest"
SCHEMA_VERSION = 1
AI_ID = "yuki"
# 名前付き AI の名前は変えない（#305 の正式名）。
AI_NAME = "雪の村の死神ユキムラ"
ISSUE_NUMBER = 305
PARENT_ISSUE_NUMBER = 205
# 探索は既存の汎用 αβ 探索（tools/alpha_beta）を使う。ユキムラ固有の探索は別途実装する。
SEARCH_COMPONENT = "kadoka.alpha_beta"
WEIGHTS_FORMAT = "kadoka.yuki_nnue.v1"
TOP_LEVEL_KEYS = (
    "schema",
    "schema_version",
    "id",
    "display_name",
    "issue",
    "parent_issue",
    "version",
    "kind",
    "search",
    "evaluation",
    "learning",
)
VERSION_PATTERN = re.compile(r"^\d+\.\d+\.\d+$")
SHA256_PATTERN = re.compile(r"^[0-9a-f]{64}$")
EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"ManifestError": "manifest の不備を、問題の一覧つきの失敗として表す"},
#   "処理": ["問題の一覧を保持する"],
#   "フィールド": {"problems": "場所と理由を書いた文字列の一覧"},
#   "エラー": {"ManifestError": "manifest を読めない、または検査に通らないとき送出される"}
# }
class ManifestError(Exception):
    def __init__(self, problems: list[str]) -> None:
        super().__init__("; ".join(problems))
        self.problems = problems


# {
#   "責務": {"_check_keys": "オブジェクトの項目が期待どおりか（不足・未知の項目が無いか）を検査する"},
#   "処理": ["不足の項目を problems に加える", "未知の項目を problems に加える"],
#   "引数": {"obj": "検査する辞書", "keys": "必要な項目名の集合", "label": "表示用の場所", "problems": "問題の一覧（追記する）"},
#   "戻り値": {"none": "なし"},
#   "副作用": "problems に問題を追加する"
# }
def _check_keys(obj: dict, keys: set[str], label: str, problems: list[str]) -> None:
    for key in sorted(keys - set(obj)):
        problems.append(f"{label} に {key} がありません")
    for key in sorted(set(obj) - keys):
        problems.append(f"{label} に未知の項目 {key} があります")


# {
#   "責務": {"validate_manifest": "manifest の辞書が #305 の公式 AI の規則を満たすか検査する"},
#   "処理": ["項目の過不足を検査する", "schema・版・id・名前・Issue 番号を検査する", "探索・評価・学習の各節を検査する"],
#   "引数": {"data": "読み込んだ manifest の値"},
#   "戻り値": {"problems": "問題の一覧（空なら有効）"}
# }
def validate_manifest(data: object) -> list[str]:
    problems: list[str] = []
    if not isinstance(data, dict):
        return ["manifest がオブジェクトではありません"]
    _check_keys(data, set(TOP_LEVEL_KEYS), "manifest", problems)
    if data.get("schema") != SCHEMA:
        problems.append(f"schema は {SCHEMA} です")
    if data.get("schema_version") != SCHEMA_VERSION or type(data.get("schema_version")) is not int:
        problems.append(f"schema_version は {SCHEMA_VERSION} です")
    if data.get("id") != AI_ID:
        problems.append(f"id は {AI_ID} です")
    if data.get("display_name") != AI_NAME:
        problems.append(f"display_name は {AI_NAME} です（名前は変えません）")
    if data.get("issue") != ISSUE_NUMBER or type(data.get("issue")) is not int:
        problems.append(f"issue は {ISSUE_NUMBER} です")
    if data.get("parent_issue") != PARENT_ISSUE_NUMBER or type(data.get("parent_issue")) is not int:
        problems.append(f"parent_issue は {PARENT_ISSUE_NUMBER} です")
    version = data.get("version")
    if not isinstance(version, str) or not VERSION_PATTERN.match(version):
        problems.append("version は 主.副.修正 の形式（例: 0.1.0）です")
    if data.get("kind") != "official_ai":
        problems.append("kind は official_ai です")
    _validate_search(data.get("search"), problems)
    _validate_evaluation(data.get("evaluation"), problems)
    _validate_learning(data.get("learning"), problems)
    return problems


# {
#   "責務": {"_validate_search": "探索の節が既存の汎用 αβ 探索を指すか検査する"},
#   "処理": ["項目を検査する", "component の値を検査する"],
#   "引数": {"search": "search 節の値", "problems": "問題の一覧（追記する）"},
#   "戻り値": {"none": "なし"},
#   "副作用": "problems に問題を追加する"
# }
def _validate_search(search: object, problems: list[str]) -> None:
    if not isinstance(search, dict):
        problems.append("search がオブジェクトではありません")
        return
    _check_keys(search, {"component"}, "search", problems)
    if search.get("component") != SEARCH_COMPONENT:
        problems.append(f"search.component は {SEARCH_COMPONENT} です")


# {
#   "責務": {"_validate_evaluation": "評価の節が NNUE の重みの版と sha256 を持つか検査する"},
#   "処理": ["項目を検査する", "kind・format・sha256 の形式を検査する"],
#   "引数": {"evaluation": "evaluation 節の値", "problems": "問題の一覧（追記する）"},
#   "戻り値": {"none": "なし"},
#   "副作用": "problems に問題を追加する"
# }
def _validate_evaluation(evaluation: object, problems: list[str]) -> None:
    if not isinstance(evaluation, dict):
        problems.append("evaluation がオブジェクトではありません")
        return
    _check_keys(evaluation, {"kind", "weights"}, "evaluation", problems)
    if evaluation.get("kind") != "nnue":
        problems.append("evaluation.kind は nnue です")
    weights = evaluation.get("weights")
    if not isinstance(weights, dict):
        problems.append("evaluation.weights がオブジェクトではありません")
        return
    _check_keys(weights, {"format", "sha256"}, "evaluation.weights", problems)
    if weights.get("format") != WEIGHTS_FORMAT:
        problems.append(f"evaluation.weights.format は {WEIGHTS_FORMAT} です")
    sha = weights.get("sha256")
    if not isinstance(sha, str) or not SHA256_PATTERN.match(sha):
        problems.append("evaluation.weights.sha256 は小文字16進数64桁です")


# {
#   "責務": {"_validate_learning": "学習の節が学習可能（trainable）の指定か検査する"},
#   "処理": ["項目を検査する", "mode の値を検査する"],
#   "引数": {"learning": "learning 節の値", "problems": "問題の一覧（追記する）"},
#   "戻り値": {"none": "なし"},
#   "副作用": "problems に問題を追加する"
# }
def _validate_learning(learning: object, problems: list[str]) -> None:
    if not isinstance(learning, dict):
        problems.append("learning がオブジェクトではありません")
        return
    _check_keys(learning, {"mode"}, "learning", problems)
    if learning.get("mode") != "trainable":
        problems.append("learning.mode は trainable です")


# {
#   "責務": {"load_manifest": "manifest のファイルを読み、検査に通ったものだけ返す"},
#   "処理": ["JSON として読む", "validate_manifest で検査する"],
#   "引数": {"path": "manifest のパス"},
#   "戻り値": {"data": "検査済みの manifest の辞書"},
#   "エラー": {"ManifestError": "読めない、JSON でない、または検査に通らないとき"}
# }
def load_manifest(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise ManifestError([f"manifest を読めません: {path} ({error})"]) from error
    problems = validate_manifest(data)
    if problems:
        raise ManifestError(problems)
    return data


# {
#   "責務": {"file_sha256": "ファイルのバイト列の SHA-256 を小文字16進数で返す"},
#   "処理": ["ファイルを読み、ハッシュを計算する"],
#   "引数": {"path": "対象のファイル"},
#   "戻り値": {"digest": "小文字16進数64桁"},
#   "エラー": {"OSError": "読めないとき（呼び出し側で扱う）"}
# }
def file_sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


# {
#   "責務": {"build_manifest": "重みファイルの sha256 を入れた manifest の辞書を作る"},
#   "処理": ["重みファイルのハッシュを計算する", "固定の項目と version で辞書を組む", "作った辞書を検査する"],
#   "引数": {"weights_path": "NNUE 重みファイル", "version": "公式 AI の版（主.副.修正）"},
#   "戻り値": {"data": "検査済みの manifest の辞書"},
#   "エラー": {"ManifestError": "version が不正なとき"}
# }
def build_manifest(weights_path: Path, version: str) -> dict:
    data = {
        "schema": SCHEMA,
        "schema_version": SCHEMA_VERSION,
        "id": AI_ID,
        "display_name": AI_NAME,
        "issue": ISSUE_NUMBER,
        "parent_issue": PARENT_ISSUE_NUMBER,
        "version": version,
        "kind": "official_ai",
        "search": {"component": SEARCH_COMPONENT},
        "evaluation": {
            "kind": "nnue",
            "weights": {"format": WEIGHTS_FORMAT, "sha256": file_sha256(weights_path)},
        },
        "learning": {"mode": "trainable"},
    }
    problems = validate_manifest(data)
    if problems:
        raise ManifestError(problems)
    return data


# {
#   "責務": {"main": "manifest の作成（build）と検査（check）の CLI を実行する"},
#   "処理": ["引数を読む", "build は重みを検査して manifest を書く", "check は manifest を検査する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、検査や入力の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの公式 AI manifest を作成・検査します")
    sub = parser.add_subparsers(dest="command", required=True)
    build = sub.add_parser("build", help="重みファイルから manifest を作る")
    build.add_argument("--weights", required=True, type=Path, help="NNUE 重みファイル（kadoka.yuki_nnue.v1）")
    build.add_argument("--version", required=True, help="公式 AI の版（主.副.修正）")
    build.add_argument("--out", required=True, type=Path, help="出力先（既存ファイルは上書きしません）")
    check = sub.add_parser("check", help="manifest を検査する")
    check.add_argument("--manifest", required=True, type=Path, help="検査する manifest")
    args = parser.parse_args(argv)
    try:
        if args.command == "build":
            if args.out.exists():
                raise ManifestError([f"出力先が既に存在します（上書きしません）: {args.out}"])
            data = build_manifest(args.weights, args.version)
            with open(args.out, "w", encoding="utf-8") as f:
                json.dump(data, f, ensure_ascii=False, indent=2)
                f.write("\n")
            print(f"manifest を書きました: {args.out}")
        else:
            load_manifest(args.manifest)
            print("manifest は有効です")
    except ManifestError as error:
        for problem in error.problems:
            print(f"エラー: {problem}", file=sys.stderr)
        return EXIT_INVALID
    except OSError as error:
        print(f"エラー: 入出力に失敗しました: {error}", file=sys.stderr)
        return EXIT_INVALID
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
