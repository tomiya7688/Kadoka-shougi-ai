#!/usr/bin/env python3
"""番犬ヌーヌーの Territory Dataset Recipe と provenance（標準ライブラリのみ、#202 の分割 4）。

provenance（出所タグ）の検査、逸脱の分類（canonical / counter / weird）、専門 Dataset の Recipe を作ります。
Recipe は dataset_id（生成設定 hash の先頭 16 桁）と登録用の値（DATASET_FIELDS の順）を持ち、
登録の実行は `registry_bridge.py` が行います。生成の実行（対局）は行いません。
"""

from __future__ import annotations

import hashlib
import json
import math
import re
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

from banken_nunu_territory import OpeningTerritory, TerritoryState

# provenance の必須キー（この順で書く）。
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
# 学習データの出所。external は承認があった時だけ専門 Dataset に採用する。
PROVENANCE_SOURCES = ("self", "league", "external")
# 逸脱の分類。定義は暫定（#202）。
DEVIATION_BUCKETS = ("canonical", "counter", "weird")
# 設定 hash の形式（小文字の sha256 の 16 進 64 桁）。
_HASH_PATTERN = re.compile(r"^[0-9a-f]{64}$")
_SEED_MASK = (1 << 63) - 1
# Dataset の表示用 ID の長さ（設定 hash の先頭）。仮の値: #202（実測後に定義）。
DATASET_ID_LENGTH = 16


# provenance 1 件。学習データがどの縄張り・anchor・経路・設定から来たかを保持する値。
# {
#   "責務": {"Provenance": "学習データ 1 件の出所タグを検査済みの値として保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子", "anchor_id": "anchor の識別子（通しは空文字）", "route_id": "経路の識別子",
#     "generation": "世代（0 以上）", "opponent": "相手の識別子", "source": "self / league / external",
#     "deviation_ply": "逸脱した手数（逸脱しなければ -1）", "territory_state_at_start": "開始時の縄張り状態",
#     "familiarity": "開始時の信頼度（0 以上 1 以下）", "seed": "seed（0 以上 2^63 未満）", "config_hash": "生成設定の sha256"
#   },
#   "エラー": {"ValueError": "作る時に検査に違反した場合（parse_provenance で作る）"}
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
#   "処理": ["キーの過不足を検査する", "識別子・出所・状態の値を検査する", "数値の範囲と設定 hash の形式を検査する"],
#   "引数": {"raw": "出所タグの辞書"},
#   "戻り値": {"provenance": "検査済みの Provenance"},
#   "副作用": ["なし"],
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
    config_hash = text("config_hash")
    if not _HASH_PATTERN.match(config_hash):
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
        config_hash=config_hash,
    )


# provenance を専門 Dataset へ採用してよいかを決める。
# {
#   "責務": {"is_admissible_for_specialist": "出所に応じて専門 Dataset への採用可否を決める"},
#   "処理": ["self と league は採用する", "external は承認があった時だけ採用する"],
#   "引数": {"provenance": "検査済みの出所タグ", "external_approved": "外部データの利用の承認があるか"},
#   "戻り値": {"admissible": "採用してよければ True"},
#   "副作用": ["なし"],
#   "エラー": {"なし": "例外は送出しない"}
# }
def is_admissible_for_specialist(provenance: Provenance, external_approved: bool = False) -> bool:
    if provenance.source == "external":
        return external_approved
    return True


# 逸脱の経路を canonical / counter / weird に分ける（定義は暫定: #202）。
# {
#   "責務": {"classify_deviation": "逸脱の経路を、許される変化・咎めた逸脱・咎められない逸脱のいずれかに分類する"},
#   "処理": ["経路が許される変化の接頭辞なら canonical とする", "それ以外で punished なら counter とする", "それ以外は weird とする"],
#   "引数": {"territory": "縄張りの定義", "route": "逸脱を含む着手の列（空でない）", "punished": "専門側が咎めた時 True"},
#   "戻り値": {"bucket": "canonical / counter / weird のいずれか"},
#   "副作用": ["なし"],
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
#   "処理": ["キーを並べ替えた JSON（区切りは詰める、NaN 不可）にする", "UTF-8 の sha256 の 16 進数を返す"],
#   "引数": {"payload": "設定の辞書（JSON にできる値だけ）"},
#   "戻り値": {"digest": "sha256 の 16 進 64 桁"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "JSON にできない値（NaN や非対応の型）が含まれる時"}
# }
def config_hash(payload: Mapping[str, object]) -> str:
    try:
        text = json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=False, allow_nan=False)
    except (TypeError, ValueError) as error:
        raise ValueError("設定は JSON にできる値だけで書いてください") from error
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# 専門 Dataset の Recipe。採用された provenance と、登録用の設定 hash を保持する。
# {
#   "責務": {"TerritoryRecipe": "専門 Dataset 1 つ分の採用結果と登録用の値を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子", "game_id": "ゲームの識別子", "ruleset": "ルールの識別子",
#     "generation_config_hash": "生成設定の hash", "training_config_hash": "学習設定の hash（学習設定が無い時は空の辞書の hash）",
#     "source_type": "external を含めば external、無ければ self_play", "records": "採用された provenance の列",
#     "created_at": "作成日時（UTC の文字列）", "license": "利用条件"
#   },
#   "補足": ["dataset_id は生成設定 hash の先頭 16 桁（表示用の長さ。仮の値: #202）"]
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

    # {
    #   "責務": {"dataset_id": "生成設定 hash の先頭 16 桁を Dataset の ID とする"},
    #   "戻り値": {"dataset_id": "表示用の Dataset の ID"}
    # }
    @property
    def dataset_id(self) -> str:
        return self.generation_config_hash[:DATASET_ID_LENGTH]


# 出所タグの辞書の列から Recipe を作る。採用しないデータが混じれば失敗する。
# {
#   "責務": {"build_recipe": "縄張りと生成設定から、採用可能な provenance だけの専門 Dataset の Recipe を作る"},
#   "処理": [
#     "作成日時と利用条件が空でないか検査する",
#     "生成設定と学習設定の hash を求める",
#     "各 provenance を検査し、縄張り・設定 hash の一致と採用可否を確かめる",
#     "採用された件数が 0 なら失敗する",
#     "external を含めば source_type を external にする"
#   ],
#   "引数": {
#     "territory": "縄張りの定義", "generation_config": "生成設定の辞書", "training_config": "学習設定の辞書",
#     "raw_records": "出所タグの辞書の列", "created_at": "作成日時", "license": "利用条件", "external_approved": "外部データの承認"
#   },
#   "戻り値": {"recipe": "作った Recipe"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "空の項目・縄張りや設定の不一致・採用不可の provenance・採用 0 件の時"}
# }
def build_recipe(
    territory: OpeningTerritory,
    generation_config: Mapping[str, object],
    training_config: Mapping[str, object],
    raw_records: Sequence[Mapping[str, object]],
    created_at: str,
    license: str,
    external_approved: bool = False,
) -> TerritoryRecipe:
    if not created_at or not license:
        raise ValueError("created_at と license は空でない値が必要です")
    generation_hash = config_hash(generation_config)
    training_hash = config_hash(training_config)
    records: list[Provenance] = []
    for raw in raw_records:
        provenance = parse_provenance(raw)
        if provenance.territory_id != territory.territory_id:
            raise ValueError("provenance の縄張りが Recipe の縄張りと一致しません")
        if provenance.config_hash != generation_hash:
            raise ValueError("provenance の設定 hash が Recipe の生成設定と一致しません")
        if not is_admissible_for_specialist(provenance, external_approved):
            raise ValueError("採用できない出所（承認の無い外部データ）が含まれています")
        records.append(provenance)
    if not records:
        raise ValueError("採用された学習データが 0 件です")
    source_type = "external" if any(item.source == "external" for item in records) else "self_play"
    return TerritoryRecipe(
        territory_id=territory.territory_id,
        game_id=territory.game_id,
        ruleset=territory.ruleset,
        generation_config_hash=generation_hash,
        training_config_hash=training_hash,
        source_type=source_type,
        records=tuple(records),
        created_at=created_at,
        license=license,
    )


# Recipe を Dataset の登録用の辞書にする（キーは DATASET_FIELDS と同じ）。
# {
#   "責務": {"recipe_dataset_values": "Recipe を Dataset の登録用の値（13 項目）にする"},
#   "処理": ["dataset_id と生成設定・学習設定の hash を入れる", "生成元と対戦相手は空、世代は 0、用途は training にする"],
#   "引数": {"recipe": "専門 Dataset の Recipe"},
#   "戻り値": {"values": "登録用の辞書"},
#   "副作用": ["なし"],
#   "エラー": {"なし": "例外は送出しない"}
# }
def recipe_dataset_values(recipe: TerritoryRecipe) -> dict[str, object]:
    return {
        "dataset_id": recipe.dataset_id,
        "source_type": recipe.source_type,
        "generator_model_id": "",
        "generator_model_version": "",
        "opponent_model_id": "",
        "opponent_model_version": "",
        "parent_dataset_id": "",
        "generation": 0,
        "search_config_hash": recipe.generation_config_hash,
        "training_config_hash": recipe.training_config_hash,
        "created_at": recipe.created_at,
        "license": recipe.license,
        "role": "training",
    }
