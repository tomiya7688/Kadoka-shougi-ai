#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime
import json
import re
from pathlib import Path

FORMAT = "kadoka.ai_metadata.v1"
VALID_GAMES = {"othello", "shogi", "tetris"}
REQUIRED_STRING_FIELDS = (
    "model_id",
    "model_name",
    "model_version",
    "architecture",
    "game",
)
# 共通の任意の文字列項目。
OPTIONAL_STRING_FIELDS = ("format_version", "variant", "created_at")
# 共通の任意のオブジェクト項目。game_extension はゲーム固有項目の拡張点。
OPTIONAL_OBJECT_FIELDS = (
    "runtime_requirements",
    "search_config",
    "training_recipe",
    "determinism",
    "source",
    "distribution",
    "game_extension",
)
# 共通の任意の配列項目。
OPTIONAL_ARRAY_FIELDS = ("dataset_provenance", "benchmark_results")
# 文字列の中の http・https の URL。URL の中の "/" は絶対パスとして扱わない。
URL_PATTERN = re.compile(r"https?://[^\s\"'<>]*", re.IGNORECASE)
# 値の先頭または区切り文字の直後にある、絶対パス・~/・UNC・Windows の絶対パス・file:// を探す。
ABSOLUTE_PATH_PATTERN = re.compile(
    r"(?<![^\s\"'(=,;])(?:/\S|~/|[A-Za-z]:[\\/]|\\\\[^\\\s]+\\|file://)"
)
CREATED_AT_PATTERN = re.compile(r"^[0-9]{4}-[0-9]{2}-[0-9]{2}\Z")


# {
#   "責務": "日付の文字列が YYYY-MM-DD の形式で、かつ暦として存在する日付かを確かめる",
#   "引数": {"text": "検査する日付の文字列"},
#   "戻り値": "形式が正しく暦として存在すれば True、そうでなければ False"
# }
def _is_valid_created_at(text: str) -> bool:
    if not CREATED_AT_PATTERN.match(text):
        return False
    try:
        datetime.date.fromisoformat(text)
    except ValueError:
        return False
    return True


# {
#   "責務": "値の中に、端末固有の絶対パス・~/・UNC・file:// の文字列があるかを再帰的に調べる",
#   "引数": {"value": "検査する JSON 値", "location": "エラー表示用の項目名"},
#   "戻り値": "見つかった項目名の list（無ければ空）",
#   "補足": ["http・https の URL は先に取り除いてから調べる"]
# }
def _find_absolute_paths(value: object, location: str) -> list[str]:
    found: list[str] = []
    if isinstance(value, str):
        text = URL_PATTERN.sub(" ", value)
        if ABSOLUTE_PATH_PATTERN.search(text):
            found.append(location)
    elif isinstance(value, dict):
        for key, child in value.items():
            found.extend(_find_absolute_paths(child, f"{location}.{key}"))
    elif isinstance(value, list):
        for index, child in enumerate(value):
            found.extend(_find_absolute_paths(child, f"{location}[{index}]"))
    return found


# {
#   "責務": "dataset_provenance の各要素が出自の対応表として最低限の形式かを検査する",
#   "引数": {"path": "検査元のファイル", "entries": "dataset_provenance の値"},
#   "戻り値": "エラーメッセージの list（無ければ空）"
# }
def _validate_provenance(path: Path, entries: list) -> list[str]:
    errors: list[str] = []
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict):
            errors.append(
                f"{path}: META111 dataset_provenance[{index}] must be an object"
            )
            continue
        dataset_id = entry.get("dataset_id")
        if not isinstance(dataset_id, str) or not dataset_id.strip():
            errors.append(
                f"{path}: META111 dataset_provenance[{index}].dataset_id must be a non-empty string"
            )
    return errors


# {
#   "責務": "kadoka.ai_metadata.v1 の JSON ファイルを共通項目と規則に沿って検査する",
#   "引数": {"path": "検査する JSON ファイル", "expected_game": "期待するゲーム名、未指定なら None"},
#   "戻り値": "エラーメッセージの list（無ければ空）",
#   "エラー": "読めない・JSON として不正な場合は META000 を返す",
#   "補足": ["ゲーム固有の項目は game_extension か未知の項目として許可する"]
# }
def validate(path: Path, expected_game: str | None) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return [f"{path}: META000 {exc}"]

    if not isinstance(data, dict):
        return [f"{path}: META001 root must be an object"]

    if data.get("format") != FORMAT:
        errors.append(f"{path}: META101 format must be {FORMAT}")

    for field in REQUIRED_STRING_FIELDS:
        value = data.get(field)
        if not isinstance(value, str) or not value.strip():
            errors.append(f"{path}: META102 {field} must be a non-empty string")

    game = data.get("game")
    if isinstance(game, str) and game not in VALID_GAMES:
        errors.append(f"{path}: META103 unknown game: {game}")
    if expected_game and game != expected_game:
        errors.append(f"{path}: META104 expected game {expected_game}, got {game!r}")

    license_value = data.get("license")
    if isinstance(license_value, str):
        if not license_value.strip():
            errors.append(f"{path}: META105 license must not be empty")
    elif isinstance(license_value, dict):
        technical = license_value.get("technical")
        if not isinstance(technical, str) or not technical.strip():
            errors.append(
                f"{path}: META106 license.technical must be a non-empty string"
            )
    else:
        errors.append(f"{path}: META105 license must be a string or object")

    for field in OPTIONAL_OBJECT_FIELDS:
        if field in data and not isinstance(data[field], dict):
            errors.append(f"{path}: META107 {field} must be an object")

    for field in OPTIONAL_ARRAY_FIELDS:
        if field in data and not isinstance(data[field], list):
            errors.append(f"{path}: META108 {field} must be an array")

    for field in OPTIONAL_STRING_FIELDS:
        if field in data and (
            not isinstance(data[field], str) or not data[field].strip()
        ):
            errors.append(f"{path}: META112 {field} must be a non-empty string")

    created_at = data.get("created_at")
    if isinstance(created_at, str) and not _is_valid_created_at(created_at):
        errors.append(f"{path}: META110 created_at must be YYYY-MM-DD")

    if isinstance(data.get("dataset_provenance"), list):
        errors.extend(_validate_provenance(path, data["dataset_provenance"]))

    for location in _find_absolute_paths(data, "$"):
        errors.append(f"{path}: META109 absolute path is not allowed at {location}")

    return errors


# {
#   "責務": "コマンドライン引数を読み、指定された各ファイルを検査して結果を表示する",
#   "処理": ["paths を順に検査する", "エラーを表示して終了コードを決める"],
#   "戻り値": "エラーが無ければ 0、あれば 1"
# }
def main() -> int:
    parser = argparse.ArgumentParser(description="Validate kadoka.ai_metadata.v1 files")
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--game", choices=sorted(VALID_GAMES))
    args = parser.parse_args()

    errors: list[str] = []
    for path in args.paths:
        errors.extend(validate(path, args.game))

    for error in errors:
        print(error)
    if errors:
        print(f"Family metadata check: {len(errors)} error(s)")
        return 1

    print(f"Family metadata check: OK ({len(args.paths)} file(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
