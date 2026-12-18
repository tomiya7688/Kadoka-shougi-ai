#!/usr/bin/env python3
"""番犬ヌーヌーの縄張り専用 benchmark と Champion gate（#202 の分割 9）。

対局結果の辞書（zone・result・canonical_completed）から、領域ごとの勝率・完走率・fallback 使用率を出します。
昇格は SpecialistEloDelta(zone) > 0 を最低条件とし、CORE 領域は margin を要求します。
"""

from __future__ import annotations

from typing import Iterable, Mapping, Sequence

from banken_nunu_territory import TerritoryState

# 対局結果の値と勝ち点。引き分けは 0.5。
RESULT_POINTS: dict[str, float] = {"win": 1.0, "draw": 0.5, "loss": 0.0}
# CORE 領域で必要な Elo の margin。仮の値は Issue 番号を同じ行に書く（#202）。
CORE_MARGIN_ELO = 10.0  # 仮の値: #202（実測後に定義）


# 領域ごとの勝率（引き分けは 0.5）を求める。
# {
#   "責務": {"win_rate_by_zone": "対局結果を縄張りの領域ごとに集計し、勝率を求める"},
#   "処理": ["領域ごとに勝ち点を足す", "対局数で割る", "対局のない領域は含めない"],
#   "引数": {"results": "zone と result（win・draw・loss）を持つ辞書の列"},
#   "戻り値": {"rates": "領域名から勝率への対応"},
#   "エラー": {"ValueError": "未知の result がある時"}
# }
def win_rate_by_zone(results: Iterable[Mapping[str, object]]) -> dict[str, float]:
    points: dict[str, float] = {}
    games: dict[str, int] = {}
    for item in results:
        result = str(item["result"])
        if result not in RESULT_POINTS:
            raise ValueError(f"未知の result: {result}")
        zone = str(item["zone"])
        points[zone] = points.get(zone, 0.0) + RESULT_POINTS[result]
        games[zone] = games.get(zone, 0) + 1
    return {zone: points[zone] / games[zone] for zone in games}


# 正規経路を完走した割合を求める。
# {
#   "責務": {"canonical_completion_rate": "正規経路を完走した対局の割合を求める"},
#   "処理": ["完走フラグを数える", "対局数で割る"],
#   "引数": {"results": "canonical_completed を持つ辞書の列"},
#   "戻り値": {"rate": "0 以上 1 以下の割合（対局が無ければ 0.0）"}
# }
def canonical_completion_rate(results: Sequence[Mapping[str, object]]) -> float:
    if not results:
        return 0.0
    done = sum(1 for item in results if bool(item.get("canonical_completed")))
    return done / len(results)


# 定跡通りに進んで、縄張りの内部で負けた対局を最重要の失敗として集める（collapse）。
# {
#   "責務": {"collapse_cases": "正規経路を完走し、IN_TERRITORY で負けた対局を抽出する"},
#   "処理": ["完走かつ負けの対局を選ぶ", "最後の状態が IN_TERRITORY のものを残す"],
#   "引数": {"results": "canonical_completed・result・last_state を持つ辞書の列"},
#   "戻り値": {"cases": "該当する対局の列"}
# }
def collapse_cases(results: Iterable[Mapping[str, object]]) -> list[Mapping[str, object]]:
    return [
        item
        for item in results
        if bool(item.get("canonical_completed"))
        and item.get("result") == "loss"
        and item.get("last_state") == TerritoryState.IN_TERRITORY.value
    ]


# 専門モデルと比較対象の Elo の差を求める。
# {
#   "責務": {"specialist_elo_delta": "専門モデルの Elo から比較対象の Elo を引く"},
#   "引数": {"specialist_elo": "専門モデルの Elo", "baseline_elo": "比較対象の Elo"},
#   "戻り値": {"delta": "差（正なら専門モデルが上）"}
# }
def specialist_elo_delta(specialist_elo: float, baseline_elo: float) -> float:
    return specialist_elo - baseline_elo


# 領域ごとの専門性の昇格判定（Specialist Supremacy gate）。
# {
#   "責務": {"supremacy_gate": "SpecialistEloDelta(zone) が昇格条件を満たすかを判定する"},
#   "処理": ["差が 0 より大きいか見る", "CORE 領域なら CORE_MARGIN_ELO 以上か見る"],
#   "引数": {"zone": "領域名", "delta": "SpecialistEloDelta", "is_core": "CORE 領域か"},
#   "戻り値": {"passed": "昇格条件を満たせば True"},
#   "補足": ["昇格の閾値は仮の値（#202）。方針は #341 等にも適用される"]
# }
def supremacy_gate(zone: str, delta: float, is_core: bool) -> bool:
    if delta <= 0:
        return False
    if is_core:
        return delta >= CORE_MARGIN_ELO
    return True
