#!/usr/bin/env python3
"""番犬ヌーヌーの専用 benchmark の局面集合（#516、標準ライブラリのみ）。

専門モデルと baseline（通常学習・OpeningProvider-only）を対局させる開始局面の集合を定義します。
開始局面は領域（CORE・FRINGE・OUTSIDE）ごとに同じ数だけ、seed で決まる順に選びます（既定の数と seed は仮の値: #516）。
同じ集合を 2 組の baseline の両方に使い、比較の条件を揃えます。
縄張りの段階から領域への対応は `benchmark.zone_for_state` を使い、ROUTE の局面は領域が無いため集合に入れません（#516）。
開始局面の集合を usi_match に渡す入口は未実装です（usi_match は MultiPV から開始局面を乱数で作るため。#516 の残件）。
"""

from __future__ import annotations

import hashlib
import json
import random
from collections.abc import Mapping, Sequence
from dataclasses import asdict, dataclass

from benchmark import ARMS, ZONES, zone_for_state

DEFAULT_PER_ZONE = 8  # 仮の値: #516（領域ごとの開始局面の数。実測後に定義）
DEFAULT_SEED = 1  # 仮の値: #516（開始局面を選ぶ乱数の seed）


# 1 つの開始局面。
# {
#   "責務": {"PositionEntry": "benchmark の開始局面 1 件（局面の番号・領域・開始の種類・手順）を保持する"},
#   "フィールド": {
#     "position_id": "局面の番号（空でない文字列。集合の中で一意）",
#     "zone": "領域（CORE・FRINGE・OUTSIDE のどれか）",
#     "arm": "開始の種類（anchor か full）",
#     "moves": "開始局面までの指し手列（USI 形式の文字列の tuple。空も可）"
#   },
#   "エラー": {"ValueError": "番号・領域・開始の種類・指し手が不正な時"}
# }
@dataclass(frozen=True)
class PositionEntry:
    position_id: str
    zone: str
    arm: str
    moves: tuple[str, ...]

    # {
    #   "責務": {"__post_init__": "開始局面の値が範囲内か検査する"},
    #   "処理": ["position_id が空でない文字列か検査する", "zone が CORE・FRINGE・OUTSIDE のどれか検査する", "arm が anchor か full か検査する", "moves の各要素が空でない文字列か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not isinstance(self.position_id, str) or not self.position_id:
            raise ValueError("position_id は空でない文字列が必要です")
        if self.zone not in ZONES:
            raise ValueError("zone は CORE・FRINGE・OUTSIDE のどれかが必要です")
        if self.arm not in ARMS:
            raise ValueError("arm は anchor か full が必要です")
        if not all(isinstance(move, str) and move for move in self.moves):
            raise ValueError("moves は空でない文字列の列が必要です")


# 縄張りの段階から開始局面を作る（段階 → 領域は zone_for_state で決める）。
# {
#   "責務": {"entry_from_state": "縄張りの段階を領域にして PositionEntry を作る"},
#   "処理": ["zone_for_state で段階を領域にする（ROUTE などは ValueError）", "PositionEntry を作って検査する"],
#   "引数": {
#     "position_id": "局面の番号",
#     "state": "TerritoryState の値、または同じ文字列",
#     "arm": "開始の種類（anchor か full）",
#     "moves": "開始局面までの指し手列"
#   },
#   "戻り値": {"entry": "開始局面 1 件"},
#   "エラー": {"ValueError": "段階が領域に対応しない時、または PositionEntry の検査に違反した時"}
# }
def entry_from_state(position_id: str, state: object, arm: str, moves: Sequence[str]) -> PositionEntry:
    return PositionEntry(position_id=position_id, zone=zone_for_state(state), arm=arm, moves=tuple(moves))


# 辞書（JSON の 1 行）から開始局面を作る。
# {
#   "責務": {"entry_from_mapping": "JSON の辞書から PositionEntry を作る"},
#   "処理": ["必要な項目（position_id・zone・arm・moves）を取り出す", "moves を tuple にして PositionEntry を作る"],
#   "引数": {"row": "項目を持つ辞書（moves は文字列の列）"},
#   "戻り値": {"entry": "開始局面 1 件"},
#   "エラー": {"ValueError": "項目が足りない、または値が不正な時"}
# }
def entry_from_mapping(row: Mapping[str, object]) -> PositionEntry:
    missing = [key for key in ("position_id", "zone", "arm", "moves") if key not in row]
    if missing:
        raise ValueError(f"開始局面の項目が足りません: {', '.join(missing)}")
    moves = row["moves"]
    if not isinstance(moves, (list, tuple)):
        raise ValueError("moves は指し手の列が必要です")
    return PositionEntry(position_id=row["position_id"], zone=row["zone"], arm=row["arm"], moves=tuple(moves))  # type: ignore[arg-type]


# 候補から、領域ごとに同じ数の開始局面を seed で選ぶ。
# 候補が足りない領域は、足りない数を埋めずに ValueError にする（仮の値で補わない。#516）。
# {
#   "責務": {"select_position_set": "候補から領域ごとに同じ数の開始局面を、seed で決まる順に選ぶ"},
#   "処理": [
#     "番号の重複を ValueError にする",
#     "領域ごとに番号の昇順に並べ、seed の乱数で per_zone 件を選ぶ",
#     "候補が per_zone 件に足りない領域は ValueError にする",
#     "領域の順（ZONES）・番号の昇順に並べて返す"
#   ],
#   "引数": {
#     "candidates": "候補の開始局面（PositionEntry）の列",
#     "per_zone": "領域ごとの件数（1 以上）",
#     "seed": "選ぶ乱数の seed"
#   },
#   "戻り値": {"entries": "選んだ開始局面の列（領域の順、番号の昇順）"},
#   "エラー": {"ValueError": "番号が重複する時、per_zone が 1 未満の時、候補が足りない領域がある時"}
# }
def select_position_set(
    candidates: Sequence[PositionEntry], per_zone: int = DEFAULT_PER_ZONE, seed: int = DEFAULT_SEED
) -> list[PositionEntry]:
    if per_zone < 1:
        raise ValueError("per_zone は 1 以上が必要です")
    ids = [entry.position_id for entry in candidates]
    if len(set(ids)) != len(ids):
        raise ValueError("開始局面の番号が重複しています")
    rng = random.Random(seed)
    selected: list[PositionEntry] = []
    for zone in ZONES:
        pool = sorted((e for e in candidates if e.zone == zone), key=lambda e: e.position_id)
        if len(pool) < per_zone:
            raise ValueError(f"領域 {zone} の候補が {per_zone} 件に足りません（{len(pool)} 件。仕様不足のため補いません）")
        chosen = rng.sample(pool, per_zone)
        selected.extend(sorted(chosen, key=lambda e: e.position_id))
    return selected


# 開始局面の集合の指紋（SHA-256）を作る。結果の記録に付けて、同じ集合かどうかを確かめるために使う。
# {
#   "責務": {"position_set_digest": "開始局面の集合を正規化した JSON の SHA-256 を作る"},
#   "処理": ["各開始局面を辞書にし、キー順を固定した JSON にする", "UTF-8 の bytes の SHA-256 を 16 進で返す"],
#   "引数": {"entries": "開始局面の列（集合の順のまま使う）"},
#   "戻り値": {"digest": "SHA-256 の 16 進文字列（64 桁）"}
# }
def position_set_digest(entries: Sequence[PositionEntry]) -> str:
    payload = json.dumps([asdict(e) | {"moves": list(e.moves)} for e in entries], ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()
