"""番犬ヌーヌーの学習データの provenance（出所タグ）の schema と検査（ゲーム非依存、標準ライブラリのみ）。

学習データに付けるタグの必須キー・形式を決め、辞書を検査します。
採用判定（専門 Dataset へ入れてよいか）もここで決めます。
Dataset Recipe（#202 の分割 4）は、この検査結果を登録に使います。
"""

from __future__ import annotations

import hashlib
import json
import re
from dataclasses import dataclass
from enum import Enum
from typing import Any, Mapping

from banken_nunu_territory import FamiliarityLevel, TerritoryState

# provenance の必須キー。辞書はこの集合と完全に一致しなければならない（未知のキーも拒否する）。
# {
#   "責務": {"PROVENANCE_KEYS": "学習データの出所タグの必須キーの順序付きの一覧"},
#   "補足": ["キーの追加・削除は schema の版の変更として扱う"]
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

# 学習データの供給元。外部データは承認があった時だけ専門 Dataset に入れる。
# {
#   "責務": {"DataSource": "学習データの供給元（自己対局・リーグ・外部）を表す"},
#   "補足": ["league は自己生成として扱う（Recipe の source_type の対応と同じ）"]
# }
class DataSource(str, Enum):
    SELF = "self"
    LEAGUE = "league"
    EXTERNAL = "external"


# 学習データ 1 件分の出所タグ。parse_provenance で作る。
# {
#   "責務": {"Provenance": "学習データ 1 件の出所（縄張り・anchor・経路・分岐・由来）を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子（空でない文字列）",
#     "anchor_id": "anchor の識別子（空でない文字列）",
#     "route_id": "正規経路の識別子（空でない文字列）",
#     "generation": "世代の番号（0 以上の整数）",
#     "opponent": "対戦相手の識別子（自己対局は空文字列）",
#     "source": "供給元（DataSource）",
#     "deviation_ply": "相手が定跡から外れた手数（逸脱しなければ -1、外れれば 0 以上）",
#     "territory_state_at_start": "生成の開始時の縄張り状態（TerritoryState）",
#     "familiarity": "生成の開始時の信頼度の段階（FamiliarityLevel）",
#     "seed": "生成に使った seed（0 以上の整数）",
#     "config_hash": "生成設定を正規化した JSON の sha256（小文字の 16 進 64 桁）"
#   },
#   "補足": ["値の形式は parse_provenance で検査する"]
# }
@dataclass(frozen=True)
class Provenance:
    territory_id: str
    anchor_id: str
    route_id: str
    generation: int
    opponent: str
    source: DataSource
    deviation_ply: int
    territory_state_at_start: TerritoryState
    familiarity: FamiliarityLevel
    seed: int
    config_hash: str


# config_hash の形式（小文字の 16 進 64 桁）。
# {
#   "責務": {"_HASH_PATTERN": "sha256 の 16 進表記の形式を表す"}
# }
_HASH_PATTERN = re.compile(r"^[0-9a-f]{64}$")


# 整数か判定する。bool は整数として扱わない。
# {
#   "責務": {"_is_int": "値が bool 以外の整数かを判定する"},
#   "引数": {"value": "判定する値"},
#   "戻り値": {"is_int": "bool 以外の整数なら True"}
# }
def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# 空でない文字列か判定する。
# {
#   "責務": {"_is_nonempty_str": "値が空でない文字列かを判定する"},
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "空でない文字列なら True"}
# }
def _is_nonempty_str(value: Any) -> bool:
    return isinstance(value, str) and value != ""


# 生成設定を正規化した JSON の sha256 を求める。キーの順序に依存しない。
# {
#   "責務": {"config_hash": "生成設定の辞書から、再現性を確かめるための hash を求める"},
#   "処理": ["キーを並べて区切りを詰めた JSON にする", "UTF-8 にして sha256 を求める"],
#   "引数": {"config": "生成設定の辞書（JSON にできる値だけ）"},
#   "戻り値": {"hash": "小文字の 16 進 64 桁"},
#   "エラー": {"TypeError": "JSON にできない値を含む時"},
#   "補足": ["同じ設定には必ず同じ hash を返す"]
# }
def config_hash(config: Mapping[str, Any]) -> str:
    text = json.dumps(config, sort_keys=True, ensure_ascii=False, separators=(",", ":"))
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# 辞書を検査して Provenance にする。必須キーと形式に違反すれば拒否する。
# {
#   "責務": {"parse_provenance": "辞書の必須キーと形式を検査し、Provenance を作る"},
#   "処理": [
#     "キーの集合が PROVENANCE_KEYS と一致するか見る",
#     "文字列・整数・列挙の形式を 1 つずつ見る",
#     "config_hash の形式を見る"
#   ],
#   "引数": {"data": "出所タグの辞書"},
#   "戻り値": {"provenance": "検査済みの Provenance"},
#   "エラー": {"ValueError": "キーの不足・未知のキー・形式違反の時", "TypeError": "値の型が違う時（整数の欄に bool など）"},
#   "補足": ["opponent だけは空文字列を許す（自己対局は相手がいないため）"]
# }
def parse_provenance(data: Mapping[str, Any]) -> Provenance:
    # キーの過不足を拒否する
    keys = tuple(data.keys())
    missing = [key for key in PROVENANCE_KEYS if key not in data]
    unknown = [key for key in keys if key not in PROVENANCE_KEYS]
    if missing or unknown:
        raise ValueError(f"provenance のキーが不正です: 不足 {missing}、未知 {unknown}")

    # 空でない識別子
    for name in ("territory_id", "anchor_id", "route_id"):
        if not _is_nonempty_str(data[name]):
            raise ValueError(f"{name} は空でない文字列が必要です")
    # 相手の識別子は文字列（自己対局は空）
    if not isinstance(data["opponent"], str):
        raise ValueError("opponent は文字列が必要です")
    # 世代と seed は 0 以上の整数
    for name in ("generation", "seed"):
        if not _is_int(data[name]):
            raise TypeError(f"{name} は整数が必要です")
        if data[name] < 0:
            raise ValueError(f"{name} は 0 以上が必要です")
    # 逸脱の手数は -1（逸脱なし）か 0 以上
    if not _is_int(data["deviation_ply"]):
        raise TypeError("deviation_ply は整数が必要です")
    if data["deviation_ply"] < -1:
        raise ValueError("deviation_ply は -1（逸脱なし）か 0 以上が必要です")
    # 列挙の値は各 Enum の値だけを受け付ける（不明な値は ValueError）
    source = DataSource(data["source"])
    state = TerritoryState(data["territory_state_at_start"])
    level = FamiliarityLevel(data["familiarity"])
    # 設定 hash の形式
    if not isinstance(data["config_hash"], str) or _HASH_PATTERN.match(data["config_hash"]) is None:
        raise ValueError("config_hash は小文字の 16 進 64 桁が必要です")

    return Provenance(
        territory_id=data["territory_id"],
        anchor_id=data["anchor_id"],
        route_id=data["route_id"],
        generation=data["generation"],
        opponent=data["opponent"],
        source=source,
        deviation_ply=data["deviation_ply"],
        territory_state_at_start=state,
        familiarity=level,
        seed=data["seed"],
        config_hash=data["config_hash"],
    )


# 供給元の学習データを専門 Dataset に入れてよいかを決める。
# {
#   "責務": {"is_admissible_for_specialist": "供給元と外部データの承認から、専門 Dataset への採用可否を決める"},
#   "処理": ["self と league は採用する", "external は承認があった時だけ採用する"],
#   "引数": {
#     "source": "供給元（DataSource）",
#     "external_approved": "外部データの承認があるか"
#   },
#   "戻り値": {"admissible": "専門 Dataset に入れてよければ True"},
#   "補足": ["他 AI のデータを無条件に専門 Dataset へ混ぜない（Issue #202 の設計）"]
# }
def is_admissible_for_specialist(source: DataSource, external_approved: bool) -> bool:
    # 自己対局とリーグは採用する
    if source in (DataSource.SELF, DataSource.LEAGUE):
        return True
    # 外部データは承認があった時だけ採用する
    return bool(external_approved)
