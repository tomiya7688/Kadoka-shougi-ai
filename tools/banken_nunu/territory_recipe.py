#!/usr/bin/env python3
"""番犬ヌーヌーの専門 Dataset Recipe。出所の検査、重複の上限、逸脱 bucket の集計、マニフェストを作る。

共有 Dataset Pool（#197）のデータは、この Recipe の採用判定を通したものだけを使います（#202 の分割 4）。
"""

from __future__ import annotations

from collections import Counter
from typing import Iterable, Mapping

from banken_nunu_territory import (
    OpeningTerritory,
    classify_deviation,
    is_admissible_for_specialist,
    parse_provenance,
)

# 同じ棋譜（game_id）から採る件数の上限。仮の値は Issue 番号を同じ行に書く（#202）。
# {
#   "責務": {"DEFAULT_MAX_PER_GAME": "同一棋譜の大量複製を防ぐ既定の上限"},
#   "補足": ["値は #202 の実測後に定義する"]
# }
DEFAULT_MAX_PER_GAME = 50  # 仮の値: #202（実測後に定義）


# 採用判定の結果。採用したレコードと、理由別の除外件数を持つ。
# {
#   "責務": {"AdmissionResult": "採用したレコードと、除外理由ごとの件数を保持する"},
#   "フィールド": {
#     "admitted": "採用したレコードの列",
#     "rejected": "除外理由ごとの件数（invalid_provenance・not_admissible・duplicate_cap）"
#   }
# }
class AdmissionResult:
    # {
    #   "責務": {"__init__": "採用結果を保持する"},
    #   "引数": {"admitted": "採用したレコード", "rejected": "除外理由ごとの件数"}
    # }
    def __init__(self, admitted: list[dict[str, object]], rejected: Mapping[str, int]) -> None:
        self.admitted = admitted
        self.rejected = dict(rejected)


# レコードを検査して専門 Dataset へ採用する。
# {
#   "責務": {"admit_records": "provenance・出所・同一棋譜の上限でレコードを採用するか決める"},
#   "処理": [
#     "provenance を検査し、不正なら invalid_provenance とする",
#     "出所が採用できなければ not_admissible とする",
#     "同じ game_id の件数が上限に達していれば duplicate_cap とする",
#     "残ったものを採用する"
#   ],
#   "引数": {
#     "records": "provenance を含むレコードの列（game_id と provenance を持つ）",
#     "external_approved": "外部データの採用が承認されたか",
#     "max_per_game": "同一棋譜から採る上限"
#   },
#   "戻り値": {"result": "採用したレコードと除外件数"},
#   "補足": ["記録の順に上限を数える"]
# }
def admit_records(
    records: Iterable[Mapping[str, object]],
    external_approved: bool = False,
    max_per_game: int = DEFAULT_MAX_PER_GAME,
) -> AdmissionResult:
    admitted: list[dict[str, object]] = []
    rejected: Counter[str] = Counter()
    per_game: Counter[str] = Counter()
    for record in records:
        # provenance が不正なものは除外する
        try:
            prov = parse_provenance(record["provenance"])  # type: ignore[arg-type]
        except (KeyError, ValueError, TypeError):
            rejected["invalid_provenance"] += 1
            continue
        # 出所が採用できないものは除外する
        if not is_admissible_for_specialist(prov, external_approved=external_approved):
            rejected["not_admissible"] += 1
            continue
        # 同一棋譜からの件数の上限
        game_id = str(record.get("game_id", ""))
        if per_game[game_id] >= max_per_game:
            rejected["duplicate_cap"] += 1
            continue
        per_game[game_id] += 1
        admitted.append(dict(record))
    return AdmissionResult(admitted, rejected)


# 採用したレコードから、逸脱 bucket ごとの件数を求める（deviation mining の集計）。
# {
#   "責務": {"deviation_bucket_counts": "逸脱したレコードを canonical・counter・weird に分けて数える"},
#   "処理": ["逸脱していないレコード（deviation_ply が -1）を除く", "許される変化かと咎めの有無から bucket を決める", "bucket ごとに数える"],
#   "引数": {"records": "採用したレコードの列（deviation_ply・in_allowed_variation・punished を持つ）"},
#   "戻り値": {"counts": "bucket 名から件数への対応"}
# }
def deviation_bucket_counts(records: Iterable[Mapping[str, object]]) -> dict[str, int]:
    counts: Counter[str] = Counter()
    for record in records:
        if int(record.get("deviation_ply", -1)) < 0:  # type: ignore[call-overload]
            continue
        bucket = classify_deviation(bool(record.get("in_allowed_variation")), bool(record.get("punished")))
        counts[bucket.value] += 1
    return dict(counts)


# 専門 Dataset のマニフェストを作る（縄張り・件数・出所・設定の hash）。
# {
#   "責務": {"build_recipe_manifest": "採用結果から、再現に必要な情報をまとめたマニフェストを作る"},
#   "処理": ["縄張り ID と件数を入れる", "出所と逸脱 bucket の件数を数える", "上限と採用条件を入れる"],
#   "引数": {
#     "territory": "縄張りの定義",
#     "admission": "採用結果",
#     "max_per_game": "同一棋譜の上限",
#     "external_approved": "外部データの採用承認"
#   },
#   "戻り値": {"manifest": "マニフェストの辞書"}
# }
def build_recipe_manifest(
    territory: OpeningTerritory,
    admission: AdmissionResult,
    max_per_game: int,
    external_approved: bool,
) -> dict[str, object]:
    sources = Counter(str(record["provenance"]["source"]) for record in admission.admitted)  # type: ignore[index]
    return {
        "machine_id": "kadoka.shogi.banken_nunu",
        "territory_id": territory.territory_id,
        "admitted_count": len(admission.admitted),
        "sources": dict(sorted(sources.items())),
        "deviation_buckets": deviation_bucket_counts(admission.admitted),
        "rejected": dict(sorted(admission.rejected.items())),
        "max_per_game": max_per_game,
        "external_approved": external_approved,
    }
