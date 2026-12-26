"""League Dataset Export の manifest を、Dataset Registry の登録項目へ変換する（Issue #428）。

Registry への実際の登録（C++ の DatasetRegistry::add）は行わない。ここでは項目の変換と検査だけを行う。
登録の実行は依存先の CLI 化（未実装、依存: 後続の Registry 接続）の後に行う。
"""

from __future__ import annotations

import re
from typing import Any, Dict, Mapping

# export_games.py（League Dataset Export v1）と同じ規則。tests/learning_core/registry_entry_test.py で一致を検査する。
DATASET_ID_PATTERN = re.compile(r"^[a-z0-9_-]{1,128}$")
RESERVED_NAMES = frozenset(
    ["con", "prn", "aux", "nul"]
    + [f"com{i}" for i in range(1, 10)]
    + [f"lpt{i}" for i in range(1, 10)]
)
ROLES = ("training", "validation", "benchmark", "league_eval")
CREATED_AT_PATTERN = re.compile(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
# Registry へ渡す項目。games_file_sha256・game_count・skipped_count は学習サイクルの記録に残し、Registry には渡さない。
PAIR_FIELDS = (
    ("generator_model_id", "generator_model_version"),
    ("opponent_model_id", "opponent_model_version"),
)


# {
#   "責務": {"check_manifest": "manifest の項目が Registry の規則に合うかを検査する"},
#   "処理": [
#     "dataset_id が規則（小文字英数字・_・-、1〜128文字、予約名以外）に合うか調べる",
#     "source_type が self_play、generation が 0 か調べる",
#     "created_at が UTC の秒精度の形式か調べる",
#     "license が空でない文字列か調べる",
#     "role が規定の用途か調べる",
#     "モデル ID と版が対で指定されているか調べる"
#   ],
#   "引数": {"manifest": "League Dataset Export が出した manifest の辞書"},
#   "戻り値": {},
#   "副作用": {},
#   "エラー": {"ValueError": "いずれかの項目が規則に合わないとき"}
# }
def check_manifest(manifest: Mapping[str, Any]) -> None:
    dataset_id = manifest.get("dataset_id")
    if not isinstance(dataset_id, str) or not DATASET_ID_PATTERN.fullmatch(dataset_id):
        raise ValueError(f"dataset_id が規則に合いません: {dataset_id!r}")
    if dataset_id in RESERVED_NAMES:
        raise ValueError(f"dataset_id に Windows の予約名は使えません: {dataset_id!r}")
    if manifest.get("source_type") != "self_play":
        raise ValueError(f"source_type は self_play のみ対応です: {manifest.get('source_type')!r}")
    if manifest.get("generation") != 0:
        raise ValueError(f"generation は 0 のみ対応です: {manifest.get('generation')!r}")
    created_at = manifest.get("created_at")
    if not isinstance(created_at, str) or not CREATED_AT_PATTERN.fullmatch(created_at):
        raise ValueError(f"created_at は YYYY-MM-DDTHH:MM:SSZ 形式です: {created_at!r}")
    license_text = manifest.get("license")
    if not isinstance(license_text, str) or not license_text.strip():
        raise ValueError("license が空です")
    role = manifest.get("role")
    if role not in ROLES:
        raise ValueError(f"role が規定外です: {role!r}")
    for id_key, version_key in PAIR_FIELDS:
        has_id = id_key in manifest
        has_version = version_key in manifest
        if has_id != has_version:
            raise ValueError(f"{id_key} と {version_key} は対で指定します")


# {
#   "責務": {"to_registry_entry": "manifest を Dataset Registry の登録項目の辞書に変換する"},
#   "処理": [
#     "check_manifest で項目を検査する",
#     "dataset_id・source_type・generation・created_at・license・role を写す",
#     "モデル ID と版の対が指定されていれば写す",
#     "games_file_sha256・game_count・skipped_count は含めない"
#   ],
#   "引数": {"manifest": "League Dataset Export が出した manifest の辞書"},
#   "戻り値": {"entry": "Registry の登録項目（dataset_id・source_type・generation・created_at・license・role と任意のモデル情報）"},
#   "副作用": {},
#   "エラー": {"ValueError": "manifest の項目が規則に合わないとき（check_manifest と同じ）"}
# }
def to_registry_entry(manifest: Mapping[str, Any]) -> Dict[str, Any]:
    check_manifest(manifest)
    entry: Dict[str, Any] = {
        "dataset_id": manifest["dataset_id"],
        "source_type": manifest["source_type"],
        "generation": manifest["generation"],
        "created_at": manifest["created_at"],
        "license": manifest["license"],
        "role": manifest["role"],
    }
    for id_key, version_key in PAIR_FIELDS:
        if id_key in manifest:
            entry[id_key] = manifest[id_key]
            entry[version_key] = manifest[version_key]
    return entry
