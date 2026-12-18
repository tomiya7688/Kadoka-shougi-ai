"""ヒトモドキの公式 AI manifest、汎用 Preset との分離、League 登録レコード（Issue #315）。

- 公式 AI は ID `hitomodoki`、表示名「ヒトモドキ」、作者表記「Tomiya」。Preset の manifest（PRESET_CONTRACT_V1）の項目で書く。
- 汎用の Game Sequence Transformer Preset は別の ID で、ヒトモドキの語を含まない（learning_core に置く）。
- League 登録は参加者の記録（PARTICIPANT_REGISTRY_V1 の項目。ID は正規化した JSON の SHA-256）として作る。
"""

from __future__ import annotations

import hashlib
import json
import re
from typing import Any, Dict, List

from learning_core.sequence import SequenceSpec

OFFICIAL_AI_ID = "hitomodoki"
DISPLAY_NAME = "ヒトモドキ"
AUTHOR = "Tomiya"
PRESET_ID = "hitomodoki-reference"
GENERIC_PRESET_ID = "game-sequence-transformer"
COMPATIBLE_GAMES = ["shogi"]
REQUIRED_CAPABILITIES = ["legal_moves", "position_snapshot", "move_history"]
KINDS = ("technique", "official_reference")
LEARNINGS = ("none", "trainable", "fixed")
ID_PATTERN = re.compile(r"^[a-z0-9_-]+$")
MANIFEST_KEYS = {"schema", "schema_version", "id", "version", "kind", "compatible_games", "required_capabilities", "learning", "config"}


# {
#   "責務": {"official_manifest": "ヒトモドキの公式 AI の manifest を作る"},
#   "処理": ["Preset の項目（id・kind・学習の種類・対応ゲーム・必要な機能）を入れる", "公式 AI の ID・表示名・作者・既定の大きさを config に入れる"],
#   "引数": {"spec": "SequenceSpec（既定の大きさ）", "version": "版の文字列"},
#   "戻り値": {"manifest": "辞書"}
# }
def official_manifest(spec: SequenceSpec, version: str = "1.0.0") -> Dict[str, Any]:
    return {
        "schema": "kadoka.preset_manifest",
        "schema_version": 1,
        "id": PRESET_ID,
        "version": version,
        "kind": "official_reference",
        "compatible_games": list(COMPATIBLE_GAMES),
        "required_capabilities": list(REQUIRED_CAPABILITIES),
        "learning": "trainable",
        "config": {
            "official_id": OFFICIAL_AI_ID,
            "display_name": DISPLAY_NAME,
            "author": AUTHOR,
            "model": spec.to_dict(),
            "conditions": ["position_only", "last_n", "full", "full_clock", "full_trace"],
            "league_only_training": True,
        },
    }


# {
#   "責務": {"generic_preset_manifest": "汎用の Game Sequence Transformer Preset の manifest を作る（ヒトモドキの語を含まない）"},
#   "処理": ["汎用の technique として項目を入れる", "学習は trainable、対応ゲームは複数"],
#   "引数": {"spec": "SequenceSpec（既定の大きさ）", "version": "版の文字列"},
#   "戻り値": {"manifest": "辞書"}
# }
def generic_preset_manifest(spec: SequenceSpec, version: str = "1.0.0") -> Dict[str, Any]:
    return {
        "schema": "kadoka.preset_manifest",
        "schema_version": 1,
        "id": GENERIC_PRESET_ID,
        "version": version,
        "kind": "technique",
        "compatible_games": ["shogi", "chess", "othello", "mahjong", "tetris"],
        "required_capabilities": ["legal_moves", "move_history"],
        "learning": "trainable",
        "config": {"model": spec.to_dict()},
    }


# {
#   "責務": {"validate_manifest": "Preset の manifest の項目を検査し、問題の一覧を返す"},
#   "処理": ["未知の項目と schema・版を検べる", "id・kind・learning・対応ゲーム・必要な機能を検べる", "問題の一覧を作る（空なら正しい）"],
#   "引数": {"manifest": "辞書"},
#   "戻り値": {"problems": "問題の文字列の一覧。空なら正しい"}
# }
def validate_manifest(manifest: Dict[str, Any]) -> List[str]:
    problems = []
    for key in sorted(set(manifest) - MANIFEST_KEYS):
        problems.append(f"未知の項目です: {key}")
    if manifest.get("schema") != "kadoka.preset_manifest":
        problems.append("schema が kadoka.preset_manifest ではありません")
    if manifest.get("schema_version") != 1:
        problems.append("schema_version は 1 のみ対応します")
    preset_id = manifest.get("id", "")
    if not isinstance(preset_id, str) or not ID_PATTERN.match(preset_id):
        problems.append("id は英小文字・数字・ハイフン・アンダースコアのみです")
    if not manifest.get("version"):
        problems.append("version が空です")
    if manifest.get("kind") not in KINDS:
        problems.append(f"kind は {KINDS} のどれかです")
    if manifest.get("learning") not in LEARNINGS:
        problems.append(f"learning は {LEARNINGS} のどれかです")
    games = manifest.get("compatible_games")
    if not isinstance(games, list) or not games or not all(isinstance(g, str) and g for g in games):
        problems.append("compatible_games は 1 件以上の空でない文字列です")
    caps = manifest.get("required_capabilities")
    if not isinstance(caps, list) or not all(isinstance(c, str) and c for c in caps):
        problems.append("required_capabilities は空でない文字列の列です")
    if not isinstance(manifest.get("config"), dict):
        problems.append("config はオブジェクトです")
    return problems


# {
#   "責務": {"canonical_hash": "辞書を正規化した JSON の SHA-256（sha256:＋小文字 16 進 64 桁）にする"},
#   "処理": ["キー順を固定し、空白なしの JSON にする", "UTF-8 の SHA-256 を取る"],
#   "引数": {"value": "JSON にできる辞書"},
#   "戻り値": {"hash": "sha256:＋64 桁"}
# }
def canonical_hash(value: Dict[str, Any]) -> str:
    text = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return "sha256:" + hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"participant_entry": "League の参加者記録を作る（ID は項目から計算する）"},
#   "処理": ["family・kind・layer・model 参照・各設定の hash を入れる", "ID は kind・family・layer・model・hash から作る"],
#   "引数": {"model_version": "モデルの版", "model_hash": "重みの hash（sha256:＋64 桁）", "search_config": "探索設定の辞書", "time_control_config": "時間制御の辞書"},
#   "戻り値": {"entry": "辞書（id を含む）"}
# }
def participant_entry(model_version: str, model_hash: str, search_config: Dict[str, Any], time_control_config: Dict[str, Any]) -> Dict[str, str]:
    fields = {
        "kind": "experimental",
        "family": OFFICIAL_AI_ID,
        "layer": "raw",
        "model_id": PRESET_ID,
        "model_version": model_version,
        "model_hash": model_hash,
        "search_config_hash": canonical_hash(search_config),
        "orchestrator_config_hash": canonical_hash({}),
        "time_control_config_hash": canonical_hash(time_control_config),
    }
    entry = dict(fields)
    entry["id"] = canonical_hash(fields)
    return entry
