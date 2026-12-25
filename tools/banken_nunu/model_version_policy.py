"""番犬ヌーヌーの Package 登録（model-add）の版の運用判定（ゲーム非依存、標準ライブラリのみ）。

同じ model_id と model_version で内容が違う登録を拒否し、同じ内容の再登録は既存の登録として扱います（#515）。
版は呼び出し側が明示的に上げます。登録側は版を自動採番せず、登録済みの版を上書きしません。
C++ の LocalModelRegistry::add は重複を一律に拒否するため、この判定は bridge が get の結果と突き合わせて使います。
"""

from __future__ import annotations

import json
from collections.abc import Mapping
from enum import Enum
from typing import Any

# 版の最大長。model_registry の識別子制約（1〜128 文字）に合わせる。
# {
#   "責務": {"MAX_VERSION_LENGTH": "model_version の最大文字数を表す"},
#   "補足": ["model_registry v1 の ID・version の制約と同じ値"]
# }
MAX_VERSION_LENGTH = 128


# 登録判定の結果。added は新規登録、exists は同じ内容の登録済み、conflict は同じ版で内容が違うことを表す。
# {
#   "責務": {"ModelAddDecision": "model-add の登録判定の結果を表す"},
#   "補足": ["conflict の時は登録せず失敗にする。上書きは行わない"]
# }
class ModelAddDecision(str, Enum):
    ADDED = "added"
    EXISTS = "exists"
    CONFLICT = "conflict"


# model_version の形式を検査する。ASCII 英数字で始まり、英数字・dot・underscore・hyphen のみを許す。
# {
#   "責務": {"validate_model_version": "版の文字列が保存名として安全で、model_registry の制約に合うかを検査する"},
#   "処理": ["空と長さを検査する", "先頭が英数字か検査する", "使用できない文字と連続 dot を検査する"],
#   "引数": {"version": "検査する model_version の文字列"},
#   "戻り値": "なし",
#   "エラー": {"ValueError": "形式に合わない時"},
#   "補足": ["版の上げ方は呼び出し側が決める。この関数は形式だけを見る"]
# }
def validate_model_version(version: str) -> None:
    if not isinstance(version, str) or not version:
        raise ValueError("model_version は空でない文字列です")
    if len(version) > MAX_VERSION_LENGTH:
        raise ValueError("model_version は 128 文字以下です")
    if ".." in version:
        raise ValueError("model_version に連続 dot は使えません")
    if not version[0].isascii() or not version[0].isalnum():
        raise ValueError("model_version は ASCII 英数字で始めます")
    allowed = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")
    if any(ch not in allowed for ch in version):
        raise ValueError("model_version に使えない文字があります")


# 登録内容を比べるための正規化した文字列を作る。キーの順序に依存しない。
# {
#   "責務": {"_canonical_text": "登録内容を key 順に並べた JSON 文字列にして、内容の同一性を比べられるようにする"},
#   "処理": ["キーを並べて JSON にする", "非 ASCII 文字をそのまま残す"],
#   "引数": {"manifest": "比べる登録内容の辞書"},
#   "戻り値": "正規化した JSON 文字列"
# }
def _canonical_text(manifest: Mapping[str, Any]) -> str:
    return json.dumps(
        dict(manifest), sort_keys=True, ensure_ascii=False, separators=(",", ":")
    )


# 新しい登録内容の判定を行う。同じ版で内容が違えば conflict、同じ内容なら exists を返す。
# {
#   "責務": {"decide_model_add": "登録済みの版と新しい登録内容から、added・exists・conflict のどれで扱うかを決める"},
#   "処理": ["新しい内容の model_id と model_version を検査する", "登録済みが無ければ added にする", "登録済みと model_id・model_version が違えば ValueError にする", "全フィールドを正規化して比べ、同じなら exists、違えば conflict にする"],
#   "引数": {
#     "existing": "同じ model_id と model_version で登録済みの内容。無ければ None",
#     "incoming": "今回登録しようとする内容"
#   },
#   "戻り値": "ModelAddDecision",
#   "エラー": {"ValueError": "model_id・model_version が無い・不正、または登録済みの ID・版と一致しない時"},
#   "補足": ["内容の違いは artifact_sha256 などの全フィールドで判定する", "内容を変える時は model_version を上げる（上書きしない）"]
# }
def decide_model_add(
    existing: Mapping[str, Any] | None, incoming: Mapping[str, Any]
) -> ModelAddDecision:
    model_id = incoming.get("model_id")
    model_version = incoming.get("model_version")
    if not isinstance(model_id, str) or not model_id:
        raise ValueError("model_id は空でない文字列です")
    validate_model_version(model_version)
    # 登録済みが無ければ新規登録になる。
    if existing is None:
        return ModelAddDecision.ADDED
    if (
        existing.get("model_id") != model_id
        or existing.get("model_version") != model_version
    ):
        raise ValueError("登録済みの model_id・model_version が一致しません")
    if _canonical_text(existing) == _canonical_text(incoming):
        return ModelAddDecision.EXISTS
    return ModelAddDecision.CONFLICT
