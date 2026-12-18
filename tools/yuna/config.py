"""ユナの公式設定: visibility-aware schema、マニフェストの読込と検査（Issue #316）。

ユナの生徒入力は盤面・合法手・履歴・時間予算だけです。特権（探索木・専門家の出力・局後結果）は
TRAIN_PRIVILEGED / TEACHER_INTERNAL / POST_GAME_ONLY に分けて、生徒の入力から構造的に除きます。
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict

from privileged_distill.firewall import FeatureSpec, Schema, Visibility
from privileged_distill import PRESET_ID

YUNA_SCHEMA_VERSION = "yuna.schema.v1"

# {
#   "責務": {"yuna_schema": "ユナの visibility-aware schema を作る"},
#   "処理": ["生徒が観測できる項目と、特権項目の可視性を並べる"],
#   "引数": {},
#   "戻り値": {"schema": "Schema"},
#   "補足": {"将棋": "完全情報のため隠し情報（TRAIN_PRIVILEGED の hidden_*）は使わない（#316 の適用ゲームのみ）"}
# }
def yuna_schema() -> Schema:
    return Schema(
        version=YUNA_SCHEMA_VERSION,
        features=(
            FeatureSpec("board_planes", Visibility.DEPLOY_VISIBLE),
            FeatureSpec("legal_mask", Visibility.DEPLOY_VISIBLE),
            FeatureSpec("move_history", Visibility.DEPLOY_VISIBLE),
            FeatureSpec("time_budget", Visibility.DEPLOY_VISIBLE),
            FeatureSpec("teacher_search_tree", Visibility.TEACHER_INTERNAL),
            FeatureSpec("expert_outputs", Visibility.TRAIN_PRIVILEGED),
            FeatureSpec("game_result", Visibility.POST_GAME_ONLY),
            FeatureSpec("rich_target", Visibility.TARGET_ONLY),
        ),
    )


# {
#   "責務": {"config_hash": "設定の canonical JSON の SHA-256 を sha256:接頭辞付きで返す（Registry と同じ形式）"},
#   "処理": ["キーの昇順・区切り文字固定の JSON にして SHA-256 を取る"],
#   "引数": {"config": "設定の辞書"},
#   "戻り値": {"hash": "sha256:と小文字 hex 64 桁"}
# }
def config_hash(config: Dict[str, Any]) -> str:
    text = json.dumps(config, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    return "sha256:" + hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"YunaManifest": "公式個体マニフェストの検査済みの内容"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "data": "JSON の全内容", "family": "系列", "kind": "個体の種類", "layer": "層",
#     "model_id": "モデル ID", "model_version": "モデルの版"
#   }
# }
@dataclass(frozen=True)
class YunaManifest:
    data: Dict[str, Any]

    # {
    #   "責務": {"family": "系列名を返す"},
    #   "処理": ["マニフェストの値を文字列で返す"],
    #   "引数": {},
    #   "戻り値": {"value": "文字列"}
    # }
    @property
    def family(self) -> str:
        return str(self.data["family"])

    # {
    #   "責務": {"kind": "個体の種類を返す"},
    #   "処理": ["マニフェストの値を文字列で返す"],
    #   "引数": {},
    #   "戻り値": {"value": "文字列"}
    # }
    @property
    def kind(self) -> str:
        return str(self.data["kind"])

    # {
    #   "責務": {"layer": "層を返す"},
    #   "処理": ["マニフェストの値を文字列で返す"],
    #   "引数": {},
    #   "戻り値": {"value": "文字列"}
    # }
    @property
    def layer(self) -> str:
        return str(self.data["layer"])

    # {
    #   "責務": {"model_id": "モデル ID を返す"},
    #   "処理": ["マニフェストの値を文字列で返す"],
    #   "引数": {},
    #   "戻り値": {"value": "文字列"}
    # }
    @property
    def model_id(self) -> str:
        return str(self.data["model_id"])

    # {
    #   "責務": {"model_version": "モデルの版を返す"},
    #   "処理": ["マニフェストの値を文字列で返す"],
    #   "引数": {},
    #   "戻り値": {"value": "文字列"}
    # }
    @property
    def model_version(self) -> str:
        return str(self.data["model_version"])


# {
#   "責務": {"load_manifest": "公式個体マニフェストを読み、Preset・schema・リーグ規則の整合を検査する"},
#   "処理": [
#     "JSON を読む",
#     "Preset 名と schema 版が本実装と一致するかを確かめる",
#     "生徒入力に特権項目が含まれないことを schema で確かめる",
#     "リーグは自分の対局だけ（他個体の棋譜を与えない）であることを確かめる",
#     "設定の hash が内容と一致することを確かめる"
#   ],
#   "引数": {"path": "manifest.json のパス"},
#   "戻り値": {"manifest": "YunaManifest"},
#   "エラー": {"ValueError": "検査に失敗（不整合の内容を含む）"}
# }
def load_manifest(path: Path) -> YunaManifest:
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    errors = []
    if data.get("format") != "kadoka.yuna_manifest.v1":
        errors.append("format は kadoka.yuna_manifest.v1 です")
    if data.get("preset") != PRESET_ID:
        errors.append(f"preset は {PRESET_ID} です")
    if data.get("schema_version") != YUNA_SCHEMA_VERSION:
        errors.append("schema_version が本実装と一致しません")
    if data.get("league", {}).get("own_league_only") is not True:
        errors.append("リーグは自分の対局だけを学習に使います（own_league_only）")
    if data.get("league", {}).get("foreign_records_allowed") is not False:
        errors.append("他個体の棋譜は与えません（foreign_records_allowed は false）")
    schema = yuna_schema()
    for name in data.get("student_inputs", []):
        if schema.visibility_of(name) is not Visibility.DEPLOY_VISIBLE:
            errors.append(f"生徒入力に非生徒項目があります: {name}")
    for key in ("search", "orchestrator", "time_control"):
        if data.get(key + "_config_hash") != config_hash(data.get(key, {})):
            errors.append(f"{key} の hash が内容と一致しません")
    if errors:
        raise ValueError("; ".join(errors))
    return YunaManifest(data)


__all__ = ["YUNA_SCHEMA_VERSION", "yuna_schema", "config_hash", "YunaManifest", "load_manifest"]
