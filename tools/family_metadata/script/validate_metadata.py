#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime
import json
import re
from pathlib import Path

FORMAT = "kadoka.ai_metadata.v1"
MANIFEST_SCHEMA = "kadoka.model_manifest.v1"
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
#   "責務": "値の入れ子を安全に辿り、途中が辞書でなければ None を返す",
#   "引数": {"data": "辿る元の値", "keys": "順に辿るキーの列"},
#   "戻り値": "見つかった値。途中に辞書でない箇所があれば None"
# }
def _nested(data: object, *keys: str) -> object:
    current = data
    for key in keys:
        if not isinstance(current, dict):
            return None
        current = current.get(key)
    return current


# {
#   "責務": "license の値から技術モデル向けのライセンス文字列を取り出す",
#   "引数": {"value": "metadata の license（文字列または technical を持つ辞書）"},
#   "戻り値": "ライセンス文字列。取り出せなければ None"
# }
def _license_text(value: object) -> object:
    if isinstance(value, str):
        return value
    return _nested(value, "technical")


# {
#   "責務": "metadata と既存の model manifest（kadoka.model_manifest.v1）で重複する項目の値が一致するかを検査する",
#   "引数": {
#     "metadata": "kadoka.ai_metadata.v1 の値",
#     "manifest": "kadoka.model_manifest.v1 の値",
#     "path": "エラー表示用のファイル名"
#   },
#   "戻り値": "エラーメッセージの list（無ければ空）",
#   "エラー": "両方にある項目の値が違う場合は META120 から META126 を返す",
#   "補足": [
#     "対応は doc/specifications/AIモデルメタデータ.md の既存manifestとの対応表に従う",
#     "どちらかに値が無い項目は比べない（必須性は validate が検査する）"
#   ]
# }
def check_manifest_consistency(metadata: dict, manifest: dict, path: str) -> list[str]:
    # (項目名, metadata 側の値, manifest 側の値, エラーコード)
    pairs = [
        ("model_id", metadata.get("model_id"), manifest.get("model_id"), "META120"),
        ("model_version", metadata.get("model_version"), manifest.get("model_version"), "META121"),
        ("architecture", metadata.get("architecture"), manifest.get("model_type"), "META122"),
        ("license", _license_text(metadata.get("license")), manifest.get("license"), "META123"),
        (
            "source.repository",
            _nested(metadata, "source", "repository"),
            manifest.get("source_reference"),
            "META124",
        ),
        (
            "runtime_requirements.runtime",
            _nested(metadata, "runtime_requirements", "runtime"),
            manifest.get("runtime_id"),
            "META125",
        ),
        (
            "distribution.kind",
            _nested(metadata, "distribution", "kind"),
            manifest.get("source_kind"),
            "META126",
        ),
    ]
    errors: list[str] = []
    for label, meta_value, manifest_value, code in pairs:
        if meta_value is None or manifest_value is None:
            continue
        if meta_value != manifest_value:
            errors.append(
                f"{path}: {code} {label} differs from model manifest: "
                f"metadata={meta_value!r}, manifest={manifest_value!r}"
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
#   "処理": ["paths を順に検査する", "--manifest があれば schema を確かめ、重複項目の一致も検査する", "エラーを表示して終了コードを決める"],
#   "戻り値": "エラーが無ければ 0、あれば 1",
#   "エラー": "--manifest が kadoka.model_manifest.v1 のオブジェクトでない場合は META127 を返す"
# }
def main() -> int:
    parser = argparse.ArgumentParser(description="Validate kadoka.ai_metadata.v1 files")
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--game", choices=sorted(VALID_GAMES))
    parser.add_argument(
        "--manifest",
        type=Path,
        help="既存の kadoka.model_manifest.v1 ファイル。指定すると重複項目の一致も検査する",
    )
    args = parser.parse_args()

    errors: list[str] = []
    manifest = None
    if args.manifest is not None:
        try:
            manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            errors.append(f"{args.manifest}: META000 {exc}")
        else:
            # 別の JSON を渡すと比較項目が無いまま OK になるため、schema を確かめる。
            if not isinstance(manifest, dict) or manifest.get("schema") != MANIFEST_SCHEMA:
                errors.append(
                    f"{args.manifest}: META127 manifest schema must be {MANIFEST_SCHEMA}"
                )
                manifest = None
    for path in args.paths:
        errors.extend(validate(path, args.game))
        # 読めない・不正な JSON は validate が既に報告しているので、ここでは飛ばす。
        if manifest is not None:
            try:
                metadata = json.loads(path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                continue
            if isinstance(metadata, dict):
                errors.extend(check_manifest_consistency(metadata, manifest, str(path)))

    for error in errors:
        print(error)
    if errors:
        print(f"Family metadata check: {len(errors)} error(s)")
        return 1

    print(f"Family metadata check: OK ({len(args.paths)} file(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
