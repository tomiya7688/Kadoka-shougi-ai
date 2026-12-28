#!/usr/bin/env python3
"""番犬ヌーヌーの Territory Dataset Recipe（ゲーム非依存、標準ライブラリのみ、#202 の分割 4）。

専門 Dataset に採用する学習記録を、定跡上と逸脱 3 種の bucket に分けて宣言します。
deviation mining は Recipe の必須の構成で、逸脱の bucket の重みを 0 にできません。
出力の source は C++ の DatasetRecipeSource の項目名に合わせますが、登録と解決の接続はしません（#48、#202）。
"""

from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Mapping, Sequence

from banken_nunu_territory import OpeningTerritory
from deviation import DeviationKind, classify_deviation
from provenance import Provenance, config_hash, is_admissible_for_specialist

# 定跡から外れていない記録の bucket 名。
ON_ROUTE_BUCKET = "on_route"
# Recipe の bucket の順序。逸脱の 3 種は DeviationKind の値と一致する。
BUCKETS = (ON_ROUTE_BUCKET, *(kind.value for kind in DeviationKind))


# Recipe の入力になる学習記録 1 件。
# {
#   "責務": {"TerritoryRecord": "学習記録の識別子・着手列・出所・勝敗を保持する"},
#   "フィールド": {
#     "record_id": "記録の識別子（空でない）",
#     "moves": "初期局面からの着手の列",
#     "provenance": "出所タグ（deviation_ply は逸脱した手の 0 始まりの位置）",
#     "specialist_won": "専門側が勝ったか（逸脱を咎めたかの判定に使う）"
#   },
#   "エラー": {"ValueError": "識別子が空、または deviation_ply が着手列の外の時"}
# }
@dataclass(frozen=True)
class TerritoryRecord:
    record_id: str
    moves: tuple[str, ...]
    provenance: Provenance
    specialist_won: bool

    # {
    #   "責務": {"__post_init__": "識別子と逸脱位置の整合を検査する"},
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not self.record_id:
            raise ValueError("record_id が空です")
        if self.provenance.deviation_ply >= len(self.moves):
            raise ValueError("deviation_ply は着手列の範囲内が必要です")


# 専門 Dataset の Recipe の宣言。
# {
#   "責務": {"TerritoryRecipe": "縄張りと世代、bucket の重み、外部データの扱いを保持する"},
#   "フィールド": {
#     "territory": "縄張りの定義",
#     "generation": "対象の世代（0 以上）。この世代以前の記録を使う",
#     "weights": "bucket 名から混合比への対応。全 bucket に正の有限値が必要",
#     "external_approved": "外部データの承認があるか"
#   },
#   "エラー": {"ValueError": "世代が負、bucket の過不足、重みが正でない時"},
#   "補足": ["逸脱の bucket を外せないことで、deviation mining を Recipe に必ず含める"]
# }
@dataclass(frozen=True)
class TerritoryRecipe:
    territory: OpeningTerritory
    generation: int
    # 均等の重みは仮の値: #202（学習結果で実測してから調整する）
    weights: Mapping[str, float] = field(default_factory=lambda: {name: 1.0 for name in BUCKETS})  # 仮の値: #202
    external_approved: bool = False

    # {
    #   "責務": {"__post_init__": "世代と重みを検査する"},
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if self.generation < 0:
            raise ValueError("generation は 0 以上が必要です")
        if set(self.weights) != set(BUCKETS):
            raise ValueError(f"weights は {BUCKETS} の全てが必要です")
        if not all(math.isfinite(value) and value > 0 for value in self.weights.values()):
            raise ValueError("weights は正の有限値が必要です")


# 記録 1 件の bucket を決める。
# {
#   "責務": {"bucket_of": "逸脱の有無・許される変化・勝敗から bucket を決める"},
#   "処理": ["逸脱が無ければ on_route", "逸脱した手までの経路を classify_deviation で分ける（咎めは専門側の勝ち）"],
#   "引数": {"territory": "縄張りの定義", "record": "学習記録"},
#   "戻り値": {"bucket": "BUCKETS のいずれか"}
# }
def bucket_of(territory: OpeningTerritory, record: TerritoryRecord) -> str:
    ply = record.provenance.deviation_ply
    if ply < 0:
        return ON_ROUTE_BUCKET
    return classify_deviation(record.moves[: ply + 1], territory.allowed_variations, record.specialist_won).value


# Recipe に従って記録を選び、bucket ごとの source にまとめる。
# {
#   "責務": {"resolve_recipe": "採用条件を満たす記録を bucket に分け、決定的な source の一覧にする"},
#   "処理": [
#     "record_id の重複は失敗にする",
#     "別の縄張り・後の世代・未承認の外部データを除く",
#     "record_id の順に見て、同じ着手列の棋譜は 1 件だけ採用する（大量複製を防ぐ）",
#     "bucket ごとに source を作る。空の bucket は source にせず missing に記録する"
#   ],
#   "引数": {"recipe": "Recipe の宣言", "records": "学習記録の列（順序は結果に影響しない）"},
#   "戻り値": {"result": "sources（dataset_id・expected_digest・role・weight・record_ids）の列と missing の列"},
#   "エラー": {"ValueError": "record_id が重複する時"}
# }
def resolve_recipe(recipe: TerritoryRecipe, records: Sequence[TerritoryRecord]) -> dict[str, list]:
    if len({record.record_id for record in records}) != len(records):
        raise ValueError("record_id が重複しています")
    selected: dict[str, list[str]] = {name: [] for name in BUCKETS}
    seen_games: set[tuple[str, ...]] = set()
    for record in sorted(records, key=lambda item: item.record_id):
        tags = record.provenance
        if tags.territory_id != recipe.territory.territory_id or tags.generation > recipe.generation:
            continue
        if not is_admissible_for_specialist(tags.source, recipe.external_approved):
            continue
        if record.moves in seen_games:
            continue
        seen_games.add(record.moves)
        selected[bucket_of(recipe.territory, record)].append(record.record_id)
    sources = [
        {
            "dataset_id": f"banken_nunu.{recipe.territory.territory_id}.g{recipe.generation}.{name}",
            "expected_digest": config_hash({"record_ids": ids}),
            "role": "training",
            "weight": recipe.weights[name],
            "record_ids": ids,
        }
        for name, ids in selected.items()
        if ids
    ]
    return {"sources": sources, "missing": [name for name, ids in selected.items() if not ids]}
