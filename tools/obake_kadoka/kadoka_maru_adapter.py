#!/usr/bin/env python3
"""おばけ まる（Issue #203）を、かどかの league の相手として使う接続部品。

まるの実装（tools/obake_maru）は別ブランチで開発中のため、場所を環境変数 KADOKA_MARU_DIR か引数で受ける。見つからない時は利用できない（None）として扱い、代用品を黙って使わない。
"""

from __future__ import annotations

import importlib
import os
import sys
from pathlib import Path

from kadoka_core import KadokaError

# まるの実装ディレクトリを指す環境変数名。
MARU_DIR_ENV = "KADOKA_MARU_DIR"
# SFEN の駒の記号から、まるの駒の種類への対応（成駒はまるが扱わないため、成る前の種類で見せる）。
PROMOTED_AS = {"P": "G", "L": "G", "N": "G", "S": "G", "B": "B", "R": "R"}


# {
#   "責務": {"load_maru_modules": "まるの決定部品（maru_decision・maru_model）を読み込む"},
#   "処理": ["引数・環境変数・リポジトリ内の tools/obake_maru の順で場所を探す", "見つかった場所を import 経路へ足して読み込む"],
#   "引数": {"directory": "まるの実装ディレクトリ。None なら環境変数・リポジトリ内を探す"},
#   "戻り値": {"modules": "(maru_decision, maru_model)。見つからなければ None"}
# }
def load_maru_modules(directory: str | None = None):
    candidates = [directory, os.environ.get(MARU_DIR_ENV), str(Path(__file__).resolve().parents[1] / "obake_maru")]
    for candidate in candidates:
        if candidate and (Path(candidate) / "maru_decision.py").is_file():
            if candidate not in sys.path:
                sys.path.insert(0, candidate)
            return importlib.import_module("maru_decision"), importlib.import_module("maru_model")
    return None


# {
#   "責務": {"sfen_to_maru": "SFEN をまるが見る局面（MaruPosition）へ変える"},
#   "処理": ["盤を筋・段の座標の辞書にする（成駒は成る前の種類として見せる）", "持ち駒を側ごとの枚数にする", "手番を black / white にする"],
#   "引数": {"sfen": "局面の SFEN", "model": "maru_model モジュール"},
#   "戻り値": {"position": "MaruPosition"},
#   "エラー": {"KadokaError": "SFEN が読めないとき"}
# }
def sfen_to_maru(sfen: str, model):
    fields = sfen.split()
    if len(fields) < 3:
        raise KadokaError(f"SFEN が読めません: {sfen!r}")
    cells: dict = {}
    for row_index, row in enumerate(fields[0].split("/")):
        file_no, promoted = 9, False
        for char in row:
            if char.isdigit():
                file_no -= int(char)
            elif char == "+":
                promoted = True
            else:
                kind = char.upper()
                if promoted:
                    kind = PROMOTED_AS.get(kind, kind)
                cells[(file_no, row_index + 1)] = (kind, "black" if char.isupper() else "white")
                file_no -= 1
                promoted = False
    hands = {"black": {}, "white": {}}
    if fields[2] != "-":
        count = ""
        for char in fields[2]:
            if char.isdigit():
                count += char
            else:
                side = "black" if char.isupper() else "white"
                hands[side][char.upper()] = hands[side].get(char.upper(), 0) + int(count or "1")
                count = ""
    return model.MaruPosition(cells, hands, "black" if fields[1] == "b" else "white")


# {
#   "責務": {"maru_move_to_usi": "まるの手を USI の手へ変える"},
#   "引数": {"move": "maru_model.Move"},
#   "戻り値": {"usi": "USI の手の文字列"}
# }
def maru_move_to_usi(move) -> str:
    def square(point: tuple[int, int]) -> str:
        return f"{point[0]}{chr(ord('a') + point[1] - 1)}"

    if move.source is None:
        return f"{move.drop}*{square(move.target)}"
    return f"{square(move.source)}{square(move.target)}" + ("+" if move.promote else "")


# {
#   "責務": {"MaruOpponent": "まるを league の相手として指させる。Core の拒否を受けて、まる自身の再試行の上限まで刺し直す"},
#   "処理": ["局面を MaruPosition に変えて decide を呼ぶ", "judge には Core の受理判定を渡す", "手が決まらなければ None を返す"],
#   "フィールド": {"version": "まるの版（アルゴリズムの版）", "max_attempts": "1 手番の提出回数の上限（かどかの retry_limit と合わせて公平にする）"},
#   "副作用": {"_ply": "手番の数を進める"},
#   "補足": "Core の合法手一覧はまるに渡さない（まるの不完全な候補だけで指す）"
# }
class MaruOpponent:
    # {
    #   "責務": {"__init__": "まるの部品と設定を用意する"},
    #   "引数": {"seed": "整数の seed", "max_attempts": "提出回数の上限（1 以上）", "directory": "まるの実装ディレクトリ"},
    #   "エラー": {"KadokaError": "まるの実装が見つからないとき"}
    # }
    def __init__(self, seed: int, max_attempts: int, directory: str | None = None) -> None:
        loaded = load_maru_modules(directory)
        if loaded is None:
            raise KadokaError(f"まるの実装が見つかりません（{MARU_DIR_ENV} に tools/obake_maru の場所を指定してください。#203）")
        self._decision, self._model = loaded
        self._seed = seed
        self._game = ""
        self._ply = 0
        self.max_attempts = max_attempts
        self.version = self._model.ALGORITHM_VERSION
        self._config = self._model.MaruConfig(max_retries=max_attempts - 1, budget_steps=10**6)

    # {
    #   "責務": {"begin_game": "新しい対局の識別子を受けて手番の数を戻す"},
    #   "引数": {"game_id": "対局の識別子"},
    #   "副作用": {"_ply": "0 に戻る"}
    # }
    def begin_game(self, game_id: str) -> None:
        self._game = game_id
        self._ply = 0

    # {
    #   "責務": {"choose": "局面からまるの 1 手を決める"},
    #   "処理": ["MaruPosition に変える", "decide を呼び、拒否は oracle.judge で受ける", "決まった手を USI にする"],
    #   "引数": {"sfen": "局面", "oracle": "CoreOracle"},
    #   "戻り値": {"usi": "受理された手。決まらなければ None"},
    #   "副作用": {"_ply": "進む"}
    # }
    def choose(self, sfen: str, oracle) -> str | None:
        position = sfen_to_maru(sfen, self._model)
        self._ply += 1
        result = self._decision.decide(
            position,
            f"{self._seed}|{self._game}|{self._ply}",
            lambda _position, move: oracle.judge(sfen, maru_move_to_usi(move)),
            self._config,
        )
        accepted = [p for p in result["proposals"] if p["accepted"]]
        if not accepted:
            return None
        move_key = accepted[-1]["move"]
        source = next(m for m in self._model.generate_candidates(position) if self._model.move_key(m) == move_key)
        return maru_move_to_usi(source)
