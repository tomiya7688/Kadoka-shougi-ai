#!/usr/bin/env python3
"""将棋の局面・着手を、番犬ヌーヌーのゲーム非依存な縄張りの値へ変換する adapter 層。

SFEN と USI の着手だけを扱い、将棋の合法手生成は行いません。
将棋の型はこのモジュールに閉じ、コア（banken_nunu_territory.py）は文字列だけを見ます。
"""

from __future__ import annotations

import re
from typing import Callable, Iterable, Mapping, Sequence

from banken_nunu_territory import MoveSource, Observation, OpeningTerritory

# 将棋の識別子。コアの game_id に入れる。
SHOGI_GAME_ID = "shogi"

# USI の着手の形式。通常の移動・成り・駒打ちを受け付ける。
USI_MOVE_PATTERN = re.compile(r"^(?:[1-9][a-i][1-9][a-i]\+?|[PLNSGBRK]\*[1-9][a-i])$")


# SFEN から手数を除いた局面の識別子（盤面・手番・持ち駒）を作る。
# {
#   "責務": {"sfen_position_id": "SFEN から手数を除き、同一局面の識別子を作る"},
#   "処理": ["空白で分ける", "先頭 3 項目（盤面・手番・持ち駒）を取る", "空白で連結する"],
#   "引数": {"sfen": "SFEN 文字列（手数を含んでもよい）"},
#   "戻り値": {"position_id": "手数を除いた局面の識別子"},
#   "エラー": {"ValueError": "盤面・手番・持ち駒の 3 項目が無い時"}
# }
def sfen_position_id(sfen: str) -> str:
    parts = sfen.split()
    if len(parts) < 3:
        raise ValueError("SFEN には盤面・手番・持ち駒の 3 項目が必要です")
    return " ".join(parts[:3])


# USI の着手列を検査し、コアの経路（tuple）にする。
# {
#   "責務": {"route_from_usi": "USI の着手列を検査して経路の tuple にする"},
#   "処理": ["各着手を USI の形式で検査する", "tuple にする"],
#   "引数": {"moves": "USI の着手の列"},
#   "戻り値": {"route": "着手の tuple"},
#   "エラー": {"ValueError": "USI の形式に合わない着手がある時"}
# }
def route_from_usi(moves: Iterable[str]) -> tuple[str, ...]:
    route = tuple(moves)
    for move in route:
        if not USI_MOVE_PATTERN.match(move):
            raise ValueError(f"USI の着手の形式が不正です: {move}")
    return route


# JSON 形式の縄張り定義を、コアの OpeningTerritory にする。
# {
#   "責務": {"territory_from_spec": "縄張りの仕様（USI と SFEN）をコアの値に変換する"},
#   "処理": ["正規経路と許す変化を USI として検査する", "anchor の SFEN を局面識別子にする", "将棋の game_id を入れて生成する"],
#   "引数": {"spec": "territory_id・ruleset・canonical_routes・anchor_sfens・allowed_variations・max_opening_ply を持つ辞書"},
#   "戻り値": {"territory": "コアの縄張り定義"},
#   "エラー": {"ValueError": "必須キーの不足、または USI や SFEN が不正な時"}
# }
def territory_from_spec(spec: Mapping[str, object]) -> OpeningTerritory:
    required = ("territory_id", "ruleset", "canonical_routes", "anchor_sfens", "allowed_variations", "max_opening_ply")
    missing = [key for key in required if key not in spec]
    if missing:
        raise ValueError("縄張り仕様の必須キーが不足: " + ", ".join(missing))
    canonical = tuple(route_from_usi(route) for route in spec["canonical_routes"])  # type: ignore[union-attr]
    allowed = tuple(route_from_usi(route) for route in spec["allowed_variations"])  # type: ignore[union-attr]
    anchors = tuple(sfen_position_id(sfen) for sfen in spec["anchor_sfens"])  # type: ignore[union-attr]
    return OpeningTerritory(
        territory_id=str(spec["territory_id"]),
        game_id=SHOGI_GAME_ID,
        ruleset=str(spec["ruleset"]),
        canonical_routes=canonical,
        anchor_positions=anchors,
        allowed_variations=allowed,
        max_opening_ply=int(spec["max_opening_ply"]),  # type: ignore[call-overload]
    )


# 盤面と履歴から、コアが使う観測を作る。
# {
#   "責務": {"observation_from_shogi": "SFEN と USI の履歴を、縄張り判定用の観測にする"},
#   "処理": ["局面識別子を作る", "同型の anchor の SFEN を識別子にする", "経路を検査して観測を作る"],
#   "引数": {
#     "sfen": "現在の局面の SFEN",
#     "moves": "開始局面からの USI の着手列",
#     "anchor_distance": "最も近い anchor からの手数の距離",
#     "coverage_visits": "学習データで同じ局面が visit された回数",
#     "equivalent_sfens": "同型へ合流した anchor の SFEN の列"
#   },
#   "戻り値": {"observation": "コアの観測"},
#   "エラー": {"ValueError": "SFEN や USI が不正な時"}
# }
def observation_from_shogi(
    sfen: str,
    moves: Sequence[str],
    anchor_distance: int,
    coverage_visits: int,
    equivalent_sfens: Sequence[str] = (),
) -> Observation:
    return Observation(
        position_id=sfen_position_id(sfen),
        route=route_from_usi(moves),
        anchor_distance=anchor_distance,
        coverage_visits=coverage_visits,
        equivalent_anchor_ids=frozenset(sfen_position_id(s) for s in equivalent_sfens),
    )


# 外部の OpeningProvider（候補を返す関数）を、コアの着手源 I/F に包む。
# {
#   "責務": {"OpeningProviderSource": "OpeningProvider の候補を MoveSource の I/F で返す adapter"},
#   "フィールド": {"provider": "SFEN を受け取り USI の候補列を返す関数"},
#   "補足": ["provider の実体（C++ の OpeningProvider を呼ぶ仕組み）は caller が渡す", "候補の順に合法手を探し、最初のものを返す"]
# }
class OpeningProviderSource:
    # {
    #   "責務": {"__init__": "候補を返す関数を保持する"},
    #   "引数": {"provider": "SFEN から USI 候補の列を返す関数"}
    # }
    def __init__(self, provider: Callable[[str], Sequence[str]], sfen_by_position: Mapping[str, str]) -> None:
        self._provider = provider
        self._sfen_by_position = dict(sfen_by_position)

    # {
    #   "責務": {"select_move": "OpeningProvider の候補のうち、最初の合法手を返す"},
    #   "処理": ["位置識別子から SFEN を引く", "候補を得る", "候補の順に合法手かを見る"],
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "最初の合法な候補。無ければ None"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        sfen = self._sfen_by_position.get(position_id)
        if sfen is None:
            return None
        legal = set(legal_moves)
        for candidate in self._provider(sfen):
            if candidate in legal:
                return candidate
        return None
