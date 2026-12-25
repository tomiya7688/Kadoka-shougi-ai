#!/usr/bin/env python3
"""番犬ヌーヌーの Territory Dataset の Recipe と provenance（標準ライブラリのみ、#511 / #202 の分割 4）。

provenance（出所タグ）の検査、逸脱の分類（canonical / counter / weird）、専門 Dataset の Recipe の定義を行います。
依存しない部分だけを扱います。次の部品は含めません（#202 の分割 4 の本体で行います）。
- 登録用の辞書（DatasetRegistry の 13 項目）と C++ への登録: `registry_bridge.py`（この main に無い）
- マニフェストと同一棋譜の上限: 分割 4 の本体（この main に無い）
生成（対局）と学習は行いません。承認の記録は `external_approval.py` が行います。
"""

from __future__ import annotations

import hashlib
import json
import math
import re
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

from banken_nunu_territory import OpeningTerritory, TerritoryState
from external_approval import ExternalApproval, require_external_approval

# provenance の必須キー（この順で書く）。設計書の「provenance（出所タグ）」の節と同じ順です（#511）。
# {
#   "責務": {"PROVENANCE_KEYS": "provenance の必須キーの順序付きの組を定める"},
#   "補足": ["キーの過不足の検査と、辞書にする時の並びに使う"]
# }
PROVENANCE_KEYS = (
    "territory_id",
    "anchor_id",
    "route_id",
    "generation",
    "opponent",
    "source",
    "deviation_ply",
    "territory_state_at_start",
    "familiarity",
    "seed",
    "config_hash",
)
# 学習データの出所。external は外部データの承認（ExternalApproval）が無い時は採用しない（#511）。
# {
#   "責務": {"PROVENANCE_SOURCES": "provenance の source に使える値の組を定める"},
#   "補足": ["league は自己生成として扱う（設計書の状態表）"]
# }
PROVENANCE_SOURCES = ("self", "league", "external")
# 逸脱の分類。定義は暫定です（#202）。
# {
#   "責務": {"DEVIATION_BUCKETS": "逸脱の分類名の組を定める"},
#   "補足": ["canonical は許される変化の中、counter は咎めた逸脱、weird は咎められなかった逸脱"]
# }
DEVIATION_BUCKETS = ("canonical", "counter", "weird")
# 設定 hash の形式（小文字の sha256 の 16 進 64 桁）。
# {
#   "責務": {"_HASH_PATTERN": "設定 hash の形式（小文字の 16 進 64 桁）を判定する"},
#   "補足": ["大文字や長さの違う値を拒否する"]
# }
_HASH_PATTERN = re.compile(r"^[0-9a-f]{64}$")
# seed の上限（2^63 未満）。
# {
#   "責務": {"_SEED_MASK": "seed の最大値（2^63 - 1）を定める"},
#   "補足": ["64 ビット符号付き整数の範囲に収めるため"]
# }
_SEED_MASK = (1 << 63) - 1
# Dataset の表示用 ID の長さ（生成設定 hash の先頭の桁数）。
# 16 桁に決めた理由は設計書の「決定事項と退けた案」を参照します（#511）。
# 完全な hash は provenance の config_hash（64 桁）に残るため、表示を短くしても識別は失われません（#511）。
# {
#   "責務": {"DATASET_ID_LENGTH": "Dataset の表示用 ID の桁数を定める"},
#   "補足": ["16 桁の採用は #511 で決めた。Recipe 本体（#202 の分割 4）も同じ長さで使う（#202）"]
# }
DATASET_ID_LENGTH = 16


# provenance 1 件。学習データがどの縄張り・anchor・経路・設定から来たかを保持する、検査済みの値。
# {
#   "責務": {"Provenance": "学習データ 1 件の出所タグを、検査済みの値として保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子",
#     "anchor_id": "anchor の識別子（通しで生成した時は空文字）",
#     "route_id": "経路の識別子",
#     "generation": "世代（0 以上）",
#     "opponent": "相手の識別子",
#     "source": "self / league / external のいずれか",
#     "deviation_ply": "逸脱した手数（逸脱しなければ -1）",
#     "territory_state_at_start": "開始時の縄張り状態（TerritoryState の値）",
#     "familiarity": "開始時の信頼度（0 以上 1 以下）",
#     "seed": "seed（0 以上 2^63 未満）",
#     "config_hash": "生成設定を正規化した JSON の sha256（64 桁）"
#   },
#   "補足": ["作る時は parse_provenance を通す（直接作っても検査は後の段で行われる）"]
# }
@dataclass(frozen=True)
class Provenance:
    territory_id: str
    anchor_id: str
    route_id: str
    generation: int
    opponent: str
    source: str
    deviation_ply: int
    territory_state_at_start: str
    familiarity: float
    seed: int
    config_hash: str


# provenance の辞書を検査して Provenance にする。
# {
#   "責務": {"parse_provenance": "出所タグの辞書を必須キーと形式で検査し、Provenance にする"},
#   "処理": [
#     "キーの過不足を検査する",
#     "識別子・出所・状態の値を検査する",
#     "数値の範囲（信頼度 0〜1、seed の範囲、世代、逸脱の手数）と設定 hash の形式を検査する"
#   ],
#   "引数": {"raw": "出所タグの辞書（PROVENANCE_KEYS の全キーを持つ）"},
#   "戻り値": "検査済みの Provenance",
#   "副作用": "なし",
#   "エラー": {"ValueError": "キーの過不足・形式・範囲の違反の時"}
# }
def parse_provenance(raw: Mapping[str, object]) -> Provenance:
    if set(raw.keys()) != set(PROVENANCE_KEYS):
        raise ValueError("provenance のキーが必須のキーと一致しません")

    def text(key: str, allow_empty: bool = False) -> str:
        value = raw[key]
        if not isinstance(value, str) or (not value and not allow_empty):
            raise ValueError(f"{key} は文字列で、空でない値が必要です")
        return value

    def integer(key: str, minimum: int, maximum: int | None = None) -> int:
        value = raw[key]
        if isinstance(value, bool) or not isinstance(value, int):
            raise ValueError(f"{key} は整数が必要です")
        if value < minimum or (maximum is not None and value > maximum):
            raise ValueError(f"{key} の範囲が不正です")
        return value

    source = text("source")
    if source not in PROVENANCE_SOURCES:
        raise ValueError("source は self / league / external のいずれかが必要です")
    state = text("territory_state_at_start")
    if state not in {item.value for item in TerritoryState}:
        raise ValueError("territory_state_at_start が未知の状態です")
    familiarity = raw["familiarity"]
    if isinstance(familiarity, bool) or not isinstance(familiarity, (int, float)) or not math.isfinite(familiarity):
        raise ValueError("familiarity は有限の数値が必要です")
    if not 0.0 <= familiarity <= 1.0:
        raise ValueError("familiarity は 0 以上 1 以下が必要です")
    config_hash_value = text("config_hash")
    if not _HASH_PATTERN.match(config_hash_value):
        raise ValueError("config_hash は sha256 の 16 進 64 桁が必要です")
    return Provenance(
        territory_id=text("territory_id"),
        anchor_id=text("anchor_id", allow_empty=True),
        route_id=text("route_id"),
        generation=integer("generation", 0),
        opponent=text("opponent"),
        source=source,
        deviation_ply=integer("deviation_ply", -1),
        territory_state_at_start=state,
        familiarity=float(familiarity),
        seed=integer("seed", 0, _SEED_MASK),
        config_hash=config_hash_value,
    )


# provenance を保存用の辞書にする（キーは PROVENANCE_KEYS の順）。
# {
#   "責務": {"provenance_to_dict": "検査済みの Provenance を、保存用の辞書（必須キーの順）にする"},
#   "引数": {"provenance": "検査済みの Provenance"},
#   "戻り値": "PROVENANCE_KEYS の全キーを持つ辞書",
#   "副作用": "なし",
#   "エラー": {"なし": "例外は送出しない"}
# }
def provenance_to_dict(provenance: Provenance) -> dict[str, object]:
    return {key: getattr(provenance, key) for key in PROVENANCE_KEYS}


# provenance を専門 Dataset へ採用してよいかを決める。
# {
#   "責務": {"is_admissible_for_specialist": "出所に応じて専門 Dataset への採用可否を決める"},
#   "処理": ["self と league は採用する", "external は外部データの承認（ExternalApproval）があった時だけ採用する"],
#   "引数": {
#     "provenance": "検査済みの出所タグ",
#     "approval": "外部データの承認の値（無ければ None）"
#   },
#   "戻り値": "採用してよければ True",
#   "副作用": "なし",
#   "エラー": {"ValueError": "approval が None でも ExternalApproval でもない時"}
# }
def is_admissible_for_specialist(provenance: Provenance, approval: ExternalApproval | None = None) -> bool:
    if approval is not None and not isinstance(approval, ExternalApproval):
        raise ValueError("approval は ExternalApproval か None が必要です")
    if provenance.source == "external":
        return approval is not None
    return True


# 逸脱の経路を canonical / counter / weird に分ける（定義は暫定です: #202）。
# {
#   "責務": {"classify_deviation": "逸脱の経路を、許される変化・咎めた逸脱・咎められない逸脱のいずれかに分類する"},
#   "処理": [
#     "経路が許される変化の接頭辞なら canonical とする",
#     "それ以外で punished が True なら counter とする",
#     "それ以外は weird とする"
#   ],
#   "引数": {
#     "territory": "縄張りの定義",
#     "route": "逸脱を含む着手の列（空でない）",
#     "punished": "専門側が咎めた時 True"
#   },
#   "戻り値": "canonical / counter / weird のいずれか",
#   "副作用": "なし",
#   "エラー": {"ValueError": "経路が空の時（逸脱が無い）"}
# }
def classify_deviation(territory: OpeningTerritory, route: Sequence[str], punished: bool) -> str:
    target = tuple(route)
    if not target:
        raise ValueError("逸脱の経路は空であってはいけません")
    for variation in territory.allowed_variations:
        if len(target) <= len(variation) and variation[: len(target)] == target:
            return "canonical"
    return "counter" if punished else "weird"


# 設定を正規化した JSON の sha256 を返す（決定的な hash）。
# {
#   "責務": {"config_hash": "設定の辞書を正規化した JSON の sha256 にする"},
#   "処理": ["キーを並べ替え、区切りを詰め、NaN を禁じた JSON にする", "UTF-8 の sha256 の 16 進数を返す"],
#   "引数": {"payload": "設定の辞書（JSON にできる値だけ）"},
#   "戻り値": "sha256 の 16 進 64 桁",
#   "副作用": "なし",
#   "エラー": {"ValueError": "JSON にできない値（NaN や非対応の型）が含まれる時"}
# }
def config_hash(payload: Mapping[str, object]) -> str:
    try:
        text = json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)
    except (TypeError, ValueError) as error:
        raise ValueError("設定は JSON にできる値だけで書いてください") from error
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# 専門 Dataset の Recipe。採用された provenance と、登録の元になる設定 hash を保持する、不変の値。
# {
#   "責務": {"TerritoryRecipe": "専門 Dataset 1 つ分の採用結果を保持し、構成の整合を検査する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子",
#     "game_id": "ゲームの識別子",
#     "ruleset": "ルールの識別子",
#     "generation_config_hash": "生成設定の hash（64 桁）",
#     "training_config_hash": "学習設定の hash（学習設定が無ければ空の辞書の hash）",
#     "source_type": "external を含めば external、無ければ self_play",
#     "records": "採用された Provenance の組（1 件以上）",
#     "created_at": "作成日時の文字列（空でない）",
#     "license": "利用条件（空でない）",
#     "approval": "外部データの承認（ExternalApproval）。外部データを含まなければ None"
#   },
#   "副作用": "なし",
#   "エラー": {
#     "ValueError": "構成の不整合（空の採用、縄張り・設定 hash の不一致、source_type の不一致、承認の無い外部データ）"
#   },
#   "補足": [
#     "dataset_id は生成設定 hash の先頭 DATASET_ID_LENGTH 桁",
#     "登録の辞書への変換は分割 4 の本体（registry_bridge）で行う"
#   ]
# }
@dataclass(frozen=True)
class TerritoryRecipe:
    territory_id: str
    game_id: str
    ruleset: str
    generation_config_hash: str
    training_config_hash: str
    source_type: str
    records: tuple[Provenance, ...]
    created_at: str
    license: str
    approval: ExternalApproval | None = None

    # {
    #   "責務": {"__post_init__": "Recipe の構成が整合しているかを検査する"},
    #   "処理": [
    #     "作成日時と利用条件が空でないか検査する",
    #     "設定 hash の形式を検査する",
    #     "採用の件数が 1 以上か検査する",
    #     "各 provenance の縄張り・設定 hash が Recipe と一致するか検査する",
    #     "外部データを含むのに承認が無ければ失敗させる",
    #     "source_type が records から決まる値と一致するか検査する"
    #   ],
    #   "エラー": {"ValueError": "上記の検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not self.created_at or not self.license:
            raise ValueError("created_at と license は空でない値が必要です")
        for name, value in (
            ("generation_config_hash", self.generation_config_hash),
            ("training_config_hash", self.training_config_hash),
        ):
            if not _HASH_PATTERN.match(value):
                raise ValueError(f"{name} は sha256 の 16 進 64 桁が必要です")
        if not self.records:
            raise ValueError("採用された学習データが 0 件です")
        for record in self.records:
            if not isinstance(record, Provenance):
                raise ValueError("records は Provenance の組が必要です")
            if record.territory_id != self.territory_id:
                raise ValueError("provenance の縄張りが Recipe の縄張りと一致しません")
            if record.config_hash != self.generation_config_hash:
                raise ValueError("provenance の設定 hash が Recipe の生成設定と一致しません")
        includes_external = any(record.source == "external" for record in self.records)
        require_external_approval(includes_external, self.approval)
        if self.approval is not None and not isinstance(self.approval, ExternalApproval):
            raise ValueError("approval は ExternalApproval か None が必要です")
        expected = "external" if includes_external else "self_play"
        if self.source_type != expected:
            raise ValueError("source_type が records と一致しません")

    # {
    #   "責務": {"dataset_id": "生成設定 hash の先頭 DATASET_ID_LENGTH 桁を Dataset の ID とする"},
    #   "戻り値": "表示用の Dataset の ID（16 桁）"
    # }
    @property
    def dataset_id(self) -> str:
        return self.generation_config_hash[:DATASET_ID_LENGTH]


# 出所タグの辞書の列から Recipe を作る。採用できないデータが混じれば失敗する。
# {
#   "責務": {"build_recipe": "縄張りと生成設定から、採用可能な provenance だけの専門 Dataset の Recipe を作る"},
#   "処理": [
#     "各 provenance を検査し、縄張りが一致するか確かめる",
#     "採用の可否を確かめる（外部データは承認が無ければ拒否する）",
#     "生成設定と学習設定の hash を求める",
#     "TerritoryRecipe を作り、構成の検査を通す"
#   ],
#   "引数": {
#     "territory": "縄張りの定義",
#     "generation_config": "生成設定の辞書",
#     "training_config": "学習設定の辞書（無ければ空の辞書）",
#     "raw_records": "出所タグの辞書の列",
#     "created_at": "作成日時の文字列",
#     "license": "利用条件の文字列",
#     "approval": "外部データの承認（ExternalApproval）。外部データを含まないなら None"
#   },
#   "戻り値": "作った TerritoryRecipe",
#   "副作用": "なし",
#   "エラー": {"ValueError": "空の項目・縄張りや設定の不一致・採用不可の provenance・採用 0 件の時"}
# }
def build_recipe(
    territory: OpeningTerritory,
    generation_config: Mapping[str, object],
    training_config: Mapping[str, object],
    raw_records: Sequence[Mapping[str, object]],
    created_at: str,
    license: str,
    approval: ExternalApproval | None = None,
) -> TerritoryRecipe:
    records: list[Provenance] = []
    for raw in raw_records:
        provenance = parse_provenance(raw)
        if provenance.territory_id != territory.territory_id:
            raise ValueError("provenance の縄張りが Recipe の縄張りと一致しません")
        if not is_admissible_for_specialist(provenance, approval):
            raise ValueError("採用できない出所（承認の無い外部データ）が含まれています")
        records.append(provenance)
    # 外部データを 1 件でも含めば external、無ければ self_play（リーグは自己生成として扱う）。
    includes_external = any(record.source == "external" for record in records)
    return TerritoryRecipe(
        territory_id=territory.territory_id,
        game_id=territory.game_id,
        ruleset=territory.ruleset,
        generation_config_hash=config_hash(generation_config),
        training_config_hash=config_hash(training_config),
        source_type="external" if includes_external else "self_play",
        records=tuple(records),
        created_at=created_at,
        license=license,
        approval=approval,
    )
