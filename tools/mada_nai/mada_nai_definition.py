#!/usr/bin/env python3
"""「まだない世界」の公式AI個体定義を検査し、checkpoint の版（identity）を求める。汎用 preset とは独立した個体として扱う。"""

from __future__ import annotations

import hashlib
import json

# 公式AIの識別子と表示名。名前付き AI の名前は変えない。
OFFICIAL_ID = "mada-nai"
DISPLAY_NAME = "まだない世界"
# 親の Issue 番号（#205）と本体の Issue 番号（#301）。
PARENT_ISSUE = 205
ISSUE = 301
# 想定構成（#301 本文）。個体定義はこの全部品の版を持たなければならない。省略は不備にする。
REQUIRED_COMPONENTS = (
    "representation",
    "latent_dynamics",
    "reward",
    "policy_value",
    "planning",
    "confidence",
    "orchestrator",
)
# checkpoint identity に必要な項目（#301 コメント: 重み・planner 設定・budget・dataset recipe）。
IDENTITY_KEYS = ("components", "planner", "budget", "dataset_recipe")


# {
#   "責務": {"DefinitionError": "個体定義の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"DefinitionError": "個体定義の検査に失敗したとき、identity を求められないとき送出される"}
# }
class DefinitionError(ValueError):
    pass


# {
#   "責務": {"validate_definition": "公式AI個体定義の必須項目を検査し、不備の理由を列挙する"},
#   "処理": ["id と表示名が一致するか検査する", "汎用 preset と独立した個体か検査する", "想定構成の全部品に版があるか検査する", "identity の項目が揃っているか検査する"],
#   "引数": {"definition": "個体定義の辞書"},
#   "戻り値": {"reasons": "不備の理由の配列。空なら合格"},
#   "エラー": {}
# }
def validate_definition(definition) -> list[str]:
    if not isinstance(definition, dict):
        return ["個体定義がオブジェクトではありません"]
    reasons: list[str] = []
    if definition.get("id") != OFFICIAL_ID:
        reasons.append(f"id が {OFFICIAL_ID} ではありません")
    if definition.get("display_name") != DISPLAY_NAME:
        reasons.append(f"display_name が {DISPLAY_NAME} ではありません")
    # 公式AIは汎用 preset とは別の個体。preset を参照するだけで個体を兼ねない。
    if definition.get("kind") != "official":
        reasons.append("kind が official ではありません")
    preset_ref = definition.get("preset_ref")
    if not isinstance(preset_ref, str) or not preset_ref or preset_ref == OFFICIAL_ID:
        reasons.append("preset_ref が汎用 preset を指す空でない文字列ではありません")
    components = definition.get("components")
    if not isinstance(components, dict):
        reasons.append("components がオブジェクトではありません")
    else:
        for name in REQUIRED_COMPONENTS:
            version = components.get(name)
            if not isinstance(version, str) or not version.strip():
                reasons.append(f"想定構成の部品 {name} の版がありません")
    for key in IDENTITY_KEYS:
        if key not in definition or definition[key] in (None, "", {}):
            reasons.append(f"identity の項目 {key} がありません")
    return reasons


# {
#   "責務": {"checkpoint_identity": "個体定義から checkpoint の版文字列を決定的に求める"},
#   "処理": ["定義を validate_definition で検査する", "identity の項目だけを正規化した JSON にする", "SHA-256 の先頭12桁から版文字列を作る"],
#   "引数": {"definition": "検査済みの個体定義の辞書"},
#   "戻り値": {"version": "mada-nai-<12桁> 形式の版文字列"},
#   "エラー": {"DefinitionError": "個体定義が不備のとき送出される"}
# }
def checkpoint_identity(definition) -> str:
    reasons = validate_definition(definition)
    if reasons:
        raise DefinitionError("個体定義が不備です: " + "; ".join(reasons))
    canonical = json.dumps(
        {key: definition[key] for key in IDENTITY_KEYS},
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    )
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    return f"{OFFICIAL_ID}-{digest[:12]}"


# {
#   "責務": {"league_entry": "AI Pool/League へ独立個体として登録するための記録を作る（登録処理は行わない）"},
#   "処理": ["定義を検査する", "id・表示名・種別・identity を記録に入れる"],
#   "引数": {"definition": "検査済みの個体定義の辞書"},
#   "戻り値": {"entry": "League 登録用の辞書"},
#   "エラー": {"DefinitionError": "個体定義が不備のとき送出される"}
# }
def league_entry(definition) -> dict:
    version = checkpoint_identity(definition)
    return {
        "id": OFFICIAL_ID,
        "display_name": DISPLAY_NAME,
        "kind": "official",
        "version": version,
        "parent_issue": PARENT_ISSUE,
        "issue": ISSUE,
    }
