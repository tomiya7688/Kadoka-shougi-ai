#!/usr/bin/env python3
"""番犬ヌーヌーの Package（#202 の分割 8、標準ライブラリのみ）。

専門モデル（SpecialistModel）・定跡（OpeningBook の hash）・縄張りの判定しきい値・fallback の参照を
1 つの固定順 JSON にまとめ、その sha256 を model-add の artifact_sha256 にします。
登録の 13 項目の値（MODEL_FIELDS の順のキーを持つ辞書）を作る部分までを担当し、
実際の登録（kadoka_banken_nunu_bridge model-add）は registry_bridge.py が呼びます。
"""

from __future__ import annotations

import hashlib
import json
import re
from dataclasses import dataclass

from banken_nunu_territory import FamiliarityPolicy
from engine import MEDIUM_PREFERS
from specialist import SpecialistModel

PACKAGE_MODEL_TYPE = "banken_nunu_package"
PACKAGE_ARTIFACT_FORMAT = "banken_nunu_json"
PACKAGE_ARTIFACT_FORMAT_VERSION = 1
PACKAGE_API_VERSION = 1
PACKAGE_RUNTIME_ID = "kadoka_banken_nunu_cpu"
PACKAGE_SOURCE_KIND = "user_trained"
PACKAGE_MODEL_PREFIX = "banken_nunu_"
_KEY_PATTERN = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
_SHA256_PATTERN = re.compile(r"^[0-9a-f]{64}$")
_MAX_KEY_LENGTH = 128


# 識別子（ID・版）が登録の規則（英数字で始まり、. _ - を含み、.. を含まない）を満たすか確かめる。
# {
#   "責務": {"_check_key": "登録用の識別子の形式を検査する"},
#   "引数": {"name": "項目名", "value": "検査する識別子"},
#   "エラー": {"ValueError": "形式に違反した時"}
# }
def _check_key(name: str, value: str) -> None:
    if not value or len(value) > _MAX_KEY_LENGTH or ".." in value or not _KEY_PATTERN.match(value):
        raise ValueError(f"{name} の形式が不正です")


# 番犬ヌーヌーの Package の内容（固定順 JSON の元になる値）。
# {
#   "責務": {"BankenNunuPackage": "専門モデル・定跡・しきい値・fallback の参照を 1 つにまとめた Package の内容を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子",
#     "specialist": "専門モデル（SpecialistModel）",
#     "opening_book_sha256": "定跡 TSV の sha256（小文字 64 桁）",
#     "fallback_model_id": "fallback のモデル ID（無い時は空文字）",
#     "policy": "信頼度のしきい値（FamiliarityPolicy）",
#     "medium_prefers": "MEDIUM の比較で選ぶ側（specialist か fallback）",
#     "license": "利用条件（空でない）",
#     "min_memory_mb": "必要なメモリ（MB、0 以上）",
#     "min_threads": "必要なスレッド数（1 以上）"
#   },
#   "エラー": {"ValueError": "識別子・hash・しきい値・利用条件・資源の値が不正な時"},
#   "補足": ["値は検査してから作る（登録の前に失敗させる）"]
# }
@dataclass(frozen=True)
class BankenNunuPackage:
    territory_id: str
    specialist: SpecialistModel
    opening_book_sha256: str
    fallback_model_id: str
    policy: FamiliarityPolicy
    medium_prefers: str
    license: str
    min_memory_mb: int
    min_threads: int

    # {
    #   "責務": {"__post_init__": "Package の各項目を検査する"},
    #   "処理": ["縄張り・専門モデルの ID と版を登録の形式で検査する", "hash が小文字 64 桁か検査する", "medium_prefers・利用条件・資源を検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        _check_key("territory_id", self.territory_id)
        _check_key("specialist.model_id", self.specialist.model_id)
        _check_key("specialist.model_version", self.specialist.model_version)
        if not _SHA256_PATTERN.match(self.specialist.artifact_sha256):
            raise ValueError("専門モデルの artifact_sha256 は小文字 64 桁の hex が必要です")
        if not _SHA256_PATTERN.match(self.opening_book_sha256):
            raise ValueError("opening_book_sha256 は小文字 64 桁の hex が必要です")
        if self.fallback_model_id:
            _check_key("fallback_model_id", self.fallback_model_id)
        if self.medium_prefers not in MEDIUM_PREFERS:
            raise ValueError("medium_prefers は specialist か fallback が必要です")
        if not self.license or "\t" in self.license or "\n" in self.license:
            raise ValueError("license は空でなく、タブと改行を含めません")
        if self.min_memory_mb < 0:
            raise ValueError("min_memory_mb は 0 以上が必要です")
        if self.min_threads < 1:
            raise ValueError("min_threads は 1 以上が必要です")
        if len(PACKAGE_MODEL_PREFIX + self.territory_id) > _MAX_KEY_LENGTH:
            raise ValueError("territory_id が長すぎます")


# Package を固定順の JSON 文字列にする（キーは並べ替え、区切りは詰める）。
# {
#   "責務": {"package_json": "Package の内容を正規化した JSON 文字列にする"},
#   "引数": {"package": "Package の内容"},
#   "戻り値": {"text": "正規化された JSON（UTF-8 で hash を取る元）"}
# }
def package_json(package: BankenNunuPackage) -> str:
    payload = {
        "territory_id": package.territory_id,
        "specialist": {
            "model_id": package.specialist.model_id,
            "model_version": package.specialist.model_version,
            "artifact_sha256": package.specialist.artifact_sha256,
        },
        "opening_book_sha256": package.opening_book_sha256,
        "fallback_model_id": package.fallback_model_id,
        "policy": {
            "high_threshold": package.policy.high_threshold,
            "low_threshold": package.policy.low_threshold,
            "max_distance": package.policy.max_distance,
            "min_coverage": package.policy.min_coverage,
        },
        "medium_prefers": package.medium_prefers,
        "license": package.license,
        "min_memory_mb": package.min_memory_mb,
        "min_threads": package.min_threads,
    }
    return json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)


# Package の sha256（model-add の artifact_sha256）を求める。
# {
#   "責務": {"package_sha256": "正規化した Package JSON の sha256 を小文字 hex で返す"},
#   "引数": {"package": "Package の内容"},
#   "戻り値": {"digest": "小文字 64 桁の sha256"}
# }
def package_sha256(package: BankenNunuPackage) -> str:
    return hashlib.sha256(package_json(package).encode("utf-8")).hexdigest()


# Package を model-add の 13 項目の値（MODEL_FIELDS のキー）にする。
# {
#   "責務": {"model_values": "Package を Model の登録値（MODEL_FIELDS のキーの辞書）にする"},
#   "処理": [
#     "model_id を banken_nunu_<縄張り> にする",
#     "model_type・artifact_format・api_version などの固定値を入れる",
#     "artifact_sha256 に Package の sha256 を入れる",
#     "source_reference に専門モデルの ID と版を入れる（空にしない）"
#   ],
#   "引数": {"package": "Package の内容", "model_version": "Package の版（登録の規則に従う）"},
#   "戻り値": {"values": "MODEL_FIELDS のキーを持つ辞書"},
#   "エラー": {"ValueError": "model_version の形式が不正、または model_id が長すぎる時"}
# }
def model_values(package: BankenNunuPackage, model_version: str) -> dict[str, object]:
    _check_key("model_version", model_version)
    model_id = PACKAGE_MODEL_PREFIX + package.territory_id
    _check_key("model_id", model_id)
    return {
        "model_id": model_id,
        "model_version": model_version,
        "model_type": PACKAGE_MODEL_TYPE,
        "artifact_format": PACKAGE_ARTIFACT_FORMAT,
        "artifact_format_version": PACKAGE_ARTIFACT_FORMAT_VERSION,
        "api_version": PACKAGE_API_VERSION,
        "artifact_sha256": package_sha256(package),
        "source_kind": PACKAGE_SOURCE_KIND,
        "source_reference": f"{package.specialist.model_id}@{package.specialist.model_version}",
        "license": package.license,
        "runtime_id": PACKAGE_RUNTIME_ID,
        "min_memory_mb": package.min_memory_mb,
        "min_threads": package.min_threads,
    }

