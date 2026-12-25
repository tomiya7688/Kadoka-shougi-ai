#!/usr/bin/env python3
"""将棋の局面・着手を、番犬ヌーヌーのゲーム非依存な縄張りの値へ変換する adapter 層（#509）。

SFEN と USI の着手だけを扱い、将棋の合法手生成は行いません。
合法手の適用は caller が `apply_move` として渡します（局面の走査に使う）。
将棋の型はこのモジュールに閉じ、コア（banken_nunu_territory.py）は文字列だけを見ます。
"""

from __future__ import annotations

import json
import re
from pathlib import Path
from typing import Callable, Iterable, Mapping, Sequence

from banken_nunu_territory import Observation, OpeningTerritory

# 将棋の識別子。コアの game_id に入れる。
SHOGI_GAME_ID = "shogi"

# USI の着手の形式。通常の移動・成り・駒打ちを受け付ける。
USI_MOVE_PATTERN = re.compile(r"^(?:[1-9][a-i][1-9][a-i]\+?|[PLNSGBRK]\*[1-9][a-i])$")

# 縄張り仕様の必須キー。
REQUIRED_SPEC_KEYS = ("territory_id", "ruleset", "canonical_routes", "anchor_sfens", "allowed_variations", "max_opening_ply")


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


# 縄張り仕様（JSON の辞書）を検査し、必須キーの不足を ValueError にする。
# {
#   "責務": {"check_spec_keys": "縄張り仕様の必須キーが揃っていることを確かめる"},
#   "処理": ["必須キーのうち無いものを集める", "1 つでも無ければ ValueError にする"],
#   "引数": {"spec": "縄張り仕様の辞書"},
#   "エラー": {"ValueError": "必須キーが不足している時"}
# }
def check_spec_keys(spec: Mapping[str, object]) -> None:
    missing = [key for key in REQUIRED_SPEC_KEYS if key not in spec]
    if missing:
        raise ValueError("縄張り仕様の必須キーが不足: " + ", ".join(missing))


# JSON 形式の縄張り定義を、コアの OpeningTerritory にする。
# {
#   "責務": {"territory_from_spec": "縄張りの仕様（USI と SFEN）をコアの値に変換する"},
#   "処理": ["必須キーを検査する", "正規経路と許す変化を USI として検査する", "anchor の SFEN を局面識別子にする", "将棋の game_id を入れて生成する"],
#   "引数": {"spec": "territory_id・ruleset・canonical_routes・anchor_sfens・allowed_variations・max_opening_ply を持つ辞書"},
#   "戻り値": {"territory": "コアの縄張り定義"},
#   "エラー": {"ValueError": "必須キーの不足、または USI や SFEN が不正な時"}
# }
def territory_from_spec(spec: Mapping[str, object]) -> OpeningTerritory:
    check_spec_keys(spec)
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


# 設定ファイル（JSON）から縄張り仕様の辞書を読み、検査して返す。
# {
#   "責務": {"load_territory_spec": "設定ファイルの JSON を読み、縄張り仕様として検査する"},
#   "処理": ["ファイルを UTF-8 で読む", "JSON を解析する", "辞書であることと必須キーを検査する"],
#   "引数": {"path": "縄張り仕様の JSON ファイルのパス"},
#   "戻り値": {"spec": "検査済みの縄張り仕様の辞書"},
#   "エラー": {"ValueError": "JSON が辞書でない、または必須キーが不足している時（JSON の解析誤りも含む）"},
#   "副作用": ["ファイルを読む（書き込まない）"],
#   "補足": ["設定の形式は territory_from_spec と同じ（#509）"]
# }
def load_territory_spec(path: Path) -> dict[str, object]:
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except json.JSONDecodeError as error:
        raise ValueError(f"縄張り仕様の JSON が不正です: {error}") from error
    if not isinstance(data, dict):
        raise ValueError("縄張り仕様の JSON は辞書が必要です")
    check_spec_keys(data)
    return data


# 設定ファイル（JSON）から縄張りを取り込む入口。読込と変換をまとめて行う（#509）。
# {
#   "責務": {"territory_from_file": "縄張りの設定ファイルを読み、コアの OpeningTerritory にする入口"},
#   "処理": ["load_territory_spec で検査済みの仕様を読む", "territory_from_spec で縄張りにする"],
#   "引数": {"path": "縄張り仕様の JSON ファイルのパス"},
#   "戻り値": {"territory": "コアの縄張り定義"},
#   "エラー": {"ValueError": "JSON が不正、必須キーの不足、または USI や SFEN が不正な時", "OSError": "ファイルを読めない時"},
#   "副作用": ["ファイルを読む（書き込まない）"],
#   "補足": ["anchor への到達の走査は含まない。走査は verify_territory_anchors を caller が呼ぶ（合法手の適用が必要なため）"]
# }
def territory_from_file(path: Path) -> OpeningTerritory:
    return territory_from_spec(load_territory_spec(path))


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


# 正規経路を開始局面から走査し、anchor に到達するかを検査する（#509）。
# {
#   "責務": {"verify_route_reaches_anchor": "正規経路の各局面を走査し、いずれかが anchor に一致することを確かめる"},
#   "処理": [
#     "開始局面から各着手を apply_move で適用する",
#     "各手の後の局面の識別子を anchor の集合と比べる",
#     "一致した最初の手数を返す。一致が無ければ ValueError"
#   ],
#   "引数": {
#     "start_sfen": "経路の開始局面の SFEN",
#     "route": "USI の着手の列",
#     "anchor_positions": "縄張りの anchor の局面識別子の集合",
#     "apply_move": "SFEN と USI を受け取り、着手後の SFEN を返す関数（不正な着手は ValueError）"
#   },
#   "戻り値": {"ply": "anchor に最初に一致した手数（1 以上）"},
#   "エラー": {"ValueError": "経路が anchor に到達しない時、または apply_move が着手を拒否した時"},
#   "補足": ["合法手の判定は apply_move の責務。将棋の合法手生成はこのモジュールに入れない"]
# }
def verify_route_reaches_anchor(
    start_sfen: str,
    route: Sequence[str],
    anchor_positions: Iterable[str],
    apply_move: Callable[[str, str], str],
) -> int:
    anchors = set(anchor_positions)
    sfen = start_sfen
    for ply, move in enumerate(route, start=1):
        sfen = apply_move(sfen, move)
        if sfen_position_id(sfen) in anchors:
            return ply
    raise ValueError("正規経路が anchor に到達しません")


# 縄張りの全ての正規経路が anchor に到達することを検査する（#509）。
# {
#   "責務": {"verify_territory_anchors": "縄張りの正規経路がすべて anchor に到達することを確かめる"},
#   "処理": ["正規経路ごとに verify_route_reaches_anchor を呼ぶ", "到達しない経路があれば理由を付けて失敗にする"],
#   "引数": {
#     "territory": "検査する縄張り",
#     "start_sfen": "開始局面の SFEN",
#     "apply_move": "着手を適用する関数（verify_route_reaches_anchor と同じ）"
#   },
#   "戻り値": {"plies": "正規経路ごとに anchor へ到達した手数の列"},
#   "エラー": {"ValueError": "いずれかの正規経路が anchor に到達しない時"}
# }
def verify_territory_anchors(
    territory: OpeningTerritory,
    start_sfen: str,
    apply_move: Callable[[str, str], str],
) -> tuple[int, ...]:
    plies: list[int] = []
    for index, route in enumerate(territory.canonical_routes):
        try:
            plies.append(verify_route_reaches_anchor(start_sfen, route, territory.anchor_positions, apply_move))
        except ValueError as error:
            raise ValueError(f"正規経路 {index} が anchor に到達しません: {error}") from error
    return tuple(plies)


# 設定ファイルから縄張りを取り込み、正規経路の anchor 到達を走査で検査してから返す入口（#509）。
# {
#   "責務": {"load_verified_territory": "設定ファイルの縄張りを取り込み、全ての正規経路が anchor に到達することを確かめてから返す"},
#   "処理": ["territory_from_file で縄張りを作る", "verify_territory_anchors で正規経路の到達を走査する", "縄張りと到達した手数の列を返す"],
#   "引数": {
#     "path": "縄張り仕様の JSON ファイルのパス",
#     "start_sfen": "開始局面の SFEN",
#     "apply_move": "着手を適用する関数（verify_route_reaches_anchor と同じ）"
#   },
#   "戻り値": {"result": "(縄張り, 正規経路ごとに anchor へ到達した手数の列) の組"},
#   "エラー": {"ValueError": "JSON が不正、必須キーの不足、USI や SFEN が不正、または anchor に到達しない正規経路がある時", "OSError": "ファイルを読めない時"},
#   "副作用": ["ファイルを読む（書き込まない）"],
#   "補足": ["取り込みと検査を分けて呼び忘れを防ぐための入口。territory_from_file だけでは走査を行わない"]
# }
def load_verified_territory(
    path: Path,
    start_sfen: str,
    apply_move: Callable[[str, str], str],
) -> tuple[OpeningTerritory, tuple[int, ...]]:
    # 未決（#509）: 開始局面の SFEN を設定ファイルに持たせるかは未決。現状は start_sfen を caller が渡す。
    territory = territory_from_file(path)
    plies = verify_territory_anchors(territory, start_sfen, apply_move)
    return territory, plies


# 外部の OpeningProvider（候補を返す関数）を、コアの着手源 I/F に包む。
# {
#   "責務": {"OpeningProviderSource": "OpeningProvider の候補を MoveSource の I/F で返す adapter"},
#   "フィールド": {"provider": "SFEN を受け取り USI の候補列を返す関数"},
#   "補足": ["provider の実体（C++ の OpeningProvider を呼ぶ仕組み）は caller が渡す", "候補の順に合法手を探し、最初のものを返す"]
# }
class OpeningProviderSource:
    # {
    #   "責務": {"__init__": "候補を返す関数を保持する"},
    #   "引数": {"provider": "SFEN から USI 候補の列を返す関数", "sfen_by_position": "局面の識別子から SFEN への対応"}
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
