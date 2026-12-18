#!/usr/bin/env python3
"""真昼のほうき星の公式 AI manifest を読み、検査し、版（checkpoint）の記録を検査する。

公式の Preset（本 AI の方針）と、汎用の Preset（他の AI も使う部品）を分けて記録する。
予測の版と校正の版は別のフィールドで持ち、両方が揃った記録だけを有効とする。
"""

from __future__ import annotations

import json
import re
from pathlib import Path
from typing import Any

from risk_policy import POLICIES

# manifest の既定の場所（本ファイルと同じ場所の manifest.json）。
MANIFEST_PATH = Path(__file__).with_name("manifest.json")
OFFICIAL_ID = "hirumae-houkiboshi"
OFFICIAL_ISSUE = 308
VALUE_REPRESENTATIONS = ("categorical", "quantile")
REQUIRED_KEYS = (
    "id",
    "name",
    "issue",
    "kind",
    "value_representation",
    "model_version",
    "calibration_version",
    "official_presets",
    "generic_presets",
    "checkpoints",
)


class ManifestError(ValueError):
    pass


# {
#   "責務": {"load_manifest": "manifest の JSON を読んで検査し、辞書を返す"},
#   "処理": ["ファイルを UTF-8 の JSON として読む", "validate_manifest で検査する"],
#   "引数": {"path": "manifest のパス（省略時は MANIFEST_PATH）"},
#   "戻り値": {"manifest": "検査済みの辞書"},
#   "エラー": {"ManifestError": "JSON が壊れている、または検査に失敗したとき送出される"}
# }
def load_manifest(path: Path = MANIFEST_PATH) -> dict[str, Any]:
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise ManifestError(f"manifest の JSON が不正です: {error}") from error
    validate_manifest(data)
    return data


# {
#   "責務": {"validate_manifest": "manifest の必須項目、値の範囲、公式と汎用の分離を検査する"},
#   "処理": [
#     "必須項目がすべてあるか調べる",
#     "ID・名前・Issue 番号・種別を検査する",
#     "値の表現と版の文字列を検査する",
#     "公式 Preset が定義済みの方針か調べる",
#     "公式 Preset と汎用 Preset が重ならないことを調べる"
#   ],
#   "引数": {"data": "manifest の辞書"},
#   "戻り値": {"ok": "検査に通ったら True"},
#   "エラー": {"ManifestError": "検査に失敗したとき送出される"}
# }
def validate_manifest(data: dict[str, Any]) -> bool:
    missing = [key for key in REQUIRED_KEYS if key not in data]
    if missing:
        raise ManifestError(f"必須項目がありません: {', '.join(missing)}")
    if data["id"] != OFFICIAL_ID or data["issue"] != OFFICIAL_ISSUE or data["kind"] != "official":
        raise ManifestError("ID・Issue 番号・種別が真昼のほうき星の定義と一致しません")
    if data["value_representation"] not in VALUE_REPRESENTATIONS:
        raise ManifestError("value_representation は categorical か quantile で指定してください")
    for key in ("model_version", "calibration_version"):
        if not isinstance(data[key], str) or not data[key].strip():
            raise ManifestError(f"{key} は空でない文字列で指定してください")
    for preset in data["official_presets"]:
        if preset not in POLICIES:
            raise ManifestError(f"公式 Preset が未定義の方針です: {preset}")
    overlap = set(data["official_presets"]) & set(data["generic_presets"])
    if overlap:
        raise ManifestError(f"公式 Preset と汎用 Preset が重なっています: {sorted(overlap)}")
    participant = data.get("league", {}).get("participant")
    if participant is not None:
        validate_league_participant(participant)
    return True


# 競技個体の記録で使える種別と層（ParticipantRegistry と同じ値）。
PARTICIPANT_KINDS = ("classical", "external", "experimental")
PARTICIPANT_LAYERS = ("raw", "integrated", "full")
_HASH_PATTERN = re.compile(r"^sha256:[0-9a-f]{64}$")
_TOKEN_PATTERN = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")


# {
#   "責務": {"validate_league_participant": "AI Pool / League へ登録する個体の記録が、ParticipantRegistry の検査と同じ形式かを調べる"},
#   "処理": ["種別と層が定義済みの値か調べる", "family・model_id・model_version が ASCII の token か調べる", "3 つの設定のハッシュが sha256:<64 桁の小文字 16 進> か調べる"],
#   "引数": {"participant": "個体の記録の辞書"},
#   "戻り値": {"ok": "検査に通ったら True"},
#   "エラー": {"ManifestError": "形式が不正なとき送出される"}
# }
def validate_league_participant(participant: dict[str, Any]) -> bool:
    if participant.get("kind") not in PARTICIPANT_KINDS:
        raise ManifestError("league.participant.kind が不正です")
    if participant.get("layer") not in PARTICIPANT_LAYERS:
        raise ManifestError("league.participant.layer が不正です")
    for key in ("family", "model_id", "model_version"):
        value = participant.get(key)
        if not isinstance(value, str) or not _TOKEN_PATTERN.match(value):
            raise ManifestError(f"league.participant.{key} は英数字・.・_・- の token にしてください")
    for key in ("search_config_hash", "orchestrator_config_hash", "time_control_config_hash"):
        value = participant.get(key)
        if not isinstance(value, str) or not _HASH_PATTERN.match(value):
            raise ManifestError(f"league.participant.{key} は sha256:<64 桁の小文字 16 進> にしてください")
    return True


# {
#   "責務": {"validate_checkpoint_record": "版の記録に、予測の版と校正の版が両方そろっているかを検査する"},
#   "処理": [
#     "予測の版と校正の版が空でない文字列か調べる",
#     "両者が別のフィールドとして存在するか調べる（同じ値への統合を禁じる）",
#     "予測の版に対応する校正の版を必ず持つか調べる"
#   ],
#   "引数": {"record": "版の記録の辞書（model_version・calibration_version を含む）"},
#   "戻り値": {"ok": "検査に通ったら True"},
#   "エラー": {"ManifestError": "欠けている、または空のとき送出される"}
# }
def validate_checkpoint_record(record: dict[str, Any]) -> bool:
    for key in ("model_version", "calibration_version"):
        value = record.get(key)
        if not isinstance(value, str) or not value.strip():
            raise ManifestError(f"版の記録に {key} がありません")
    if record["model_version"] == record["calibration_version"]:
        raise ManifestError("予測の版と校正の版は別々に管理してください")
    return True
