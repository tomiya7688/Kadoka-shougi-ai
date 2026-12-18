#!/usr/bin/env python3
"""おばけ まると Core 判定器（obake_maru_core_judge）の橋渡し。

まるの局面（MaruPosition）と手（Move）を、Core の SFEN と USI の指し手へ変換する。
合法性は Core（判定器の子プロセス）だけが決める。まるは合法手生成器を持たない（Issue #203）。
"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path
from typing import Optional

from maru_model import BOARD_SIZE, HAND_TYPES, MaruPosition, Move

REPO_ROOT = Path(__file__).resolve().parents[2]
# 判定器の実行ファイル名。CMake の obake_maru_core_judge と同じ名前にする。
JUDGE_NAME = "obake_maru_core_judge"
# 判定器の場所を環境変数で指定するための名前。未指定なら build/ を探す。
JUDGE_ENV = "OBAKE_MARU_CORE_JUDGE"
# 平手の初期局面の SFEN（Core の startpos と同じ）。
STARTPOS_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# SFEN の駒文字から、まるの駒の種類へ対応させる（成駒は元の駒として見る）。
SFEN_TO_MARU = {"P": "P", "L": "L", "N": "N", "S": "S", "G": "G", "B": "B", "R": "R", "K": "K"}


# {
#   "責務": {"find_judge_binary": "判定器の実行ファイルの場所を決める"},
#   "処理": ["環境変数が指していればそれを使う", "無ければ build/ の既定の場所を使う", "どちらも無ければ FileNotFoundError にする"],
#   "戻り値": {"path": "判定器の実行ファイルのパス"},
#   "エラー": {"FileNotFoundError": "判定器が見つからないとき（cmake --build で作る）"}
# }
def find_judge_binary() -> Path:
    env = os.environ.get(JUDGE_ENV)
    candidates = [Path(env)] if env else []
    candidates.append(REPO_ROOT / "build" / JUDGE_NAME)
    for path in candidates:
        if path.is_file():
            return path
    raise FileNotFoundError(
        f"{JUDGE_NAME} が見つかりません。cmake --build build --target {JUDGE_NAME} を実行するか、{JUDGE_ENV} を指定してください"
    )


# {
#   "責務": {"CoreJudge": "Core 判定器の子プロセスへ行単位の命令を送り、合法性・合法手・適用結果を受け取る"},
#   "フィールド": {
#     "proc": "判定器の子プロセス（標準入出力をパイプで結ぶ）"
#   },
#   "副作用": {"proc": "子プロセスを起動する。close で終了させる"},
#   "エラー": {"RuntimeError": "判定器が応答しない、または error を返したとき"},
#   "補足": ["Core の合法性判定の唯一の入口。まるの候補生成には使わない"]
# }
class CoreJudge:
    # {
    #   "責務": {"__init__": "判定器の子プロセスを起動する"},
    #   "処理": ["実行ファイルを決める", "標準入出力をパイプにして起動する"],
    #   "引数": {"binary": "判定器のパス。None なら find_judge_binary で決める"},
    #   "副作用": {"proc": "子プロセスを起動する"}
    # }
    def __init__(self, binary: Optional[Path] = None) -> None:
        path = binary if binary is not None else find_judge_binary()
        self.proc = subprocess.Popen(
            [str(path)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )

    # {
    #   "責務": {"_ask": "命令を1行送り、応答の1行を受け取る"},
    #   "処理": ["命令を書いて flush する", "応答の1行を読む", "error で始まれば例外にする"],
    #   "引数": {"command": "1 行の命令"},
    #   "戻り値": {"reply": "応答の1行"},
    #   "エラー": {"RuntimeError": "応答がない、または error で始まるとき"}
    # }
    def _ask(self, command: str) -> str:
        assert self.proc.stdin is not None and self.proc.stdout is not None
        self.proc.stdin.write(command + "\n")
        self.proc.stdin.flush()
        reply = self.proc.stdout.readline()
        if reply == "":
            raise RuntimeError("Core 判定器が応答しませんでした")
        reply = reply.rstrip("\n")
        if reply.startswith("error "):
            raise RuntimeError(reply)
        return reply

    # {
    #   "責務": {"is_legal": "SFEN の局面で、USI の指し手が Core の合法手かを判定する"},
    #   "処理": ["judge 命令を送る", "legal なら True、illegal なら False を返す"],
    #   "引数": {"sfen": "判定する局面の SFEN", "usi": "判定する指し手（USI）"},
    #   "戻り値": {"legal": "合法なら True"}
    # }
    def is_legal(self, sfen: str, usi: str) -> bool:
        return self._ask(f"judge {sfen} {usi}") == "legal"

    # {
    #   "責務": {"legal_moves": "SFEN の局面の合法手を USI の文字列の列で返す（ランダム基準AI用）"},
    #   "処理": ["legal 命令を送る", "空白で分ける"],
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"moves": "合法手の USI の列。合法手が無ければ空の列"}
    # }
    def legal_moves(self, sfen: str) -> list[str]:
        reply = self._ask(f"legal {sfen}")
        return reply.split() if reply else []

    # {
    #   "責務": {"apply": "合法手を適用した後の SFEN を返す。不正な手なら None"},
    #   "処理": ["apply 命令を送る", "illegal なら None を返す"],
    #   "引数": {"sfen": "適用前の SFEN", "usi": "適用する指し手（USI）"},
    #   "戻り値": {"sfen": "適用後の SFEN。不正な手なら None"}
    # }
    def apply(self, sfen: str, usi: str) -> Optional[str]:
        reply = self._ask(f"apply {sfen} {usi}")
        return None if reply == "illegal" else reply

    # {
    #   "責務": {"close": "判定器の子プロセスを終了させる"},
    #   "処理": ["quit を送る", "終了を待つ"],
    #   "副作用": {"proc": "子プロセスを終える"}
    # }
    def close(self) -> None:
        if self.proc.poll() is None:
            try:
                assert self.proc.stdin is not None
                self.proc.stdin.write("quit\n")
                self.proc.stdin.flush()
            except (BrokenPipeError, OSError):
                pass
            self.proc.wait(timeout=10)


# {
#   "責務": {"sfen_to_maru": "Core の SFEN を、まるの観測局面（MaruPosition）へ写す"},
#   "処理": [
#     "盤の段を上から読み、筋は 9 から 1 の順に割り当てる",
#     "成駒の印（+）は外し、元の駒としてまるに見せる（まるは成駒を知らない）",
#     "持ち駒の枚数を側と種類ごとに数える"
#   ],
#   "引数": {"sfen": "Core の SFEN（4 項目）"},
#   "戻り値": {"position": "観測した局面（まるの表現）"},
#   "エラー": {"ValueError": "SFEN の形式が合わないとき"}
# }
def sfen_to_maru(sfen: str) -> MaruPosition:
    parts = sfen.split(" ")
    if len(parts) < 3:
        raise ValueError("SFEN は盤・手番・持ち駒の 3 項目以上が必要です")
    board, side_text, hand_text = parts[0], parts[1], parts[2]
    side = "black" if side_text == "b" else "white"
    cells: dict = {}
    rows = board.split("/")
    if len(rows) != BOARD_SIZE:
        raise ValueError("SFEN の盤は 9 段が必要です")
    for rank_index, row in enumerate(rows):
        rank = rank_index + 1
        file = BOARD_SIZE
        promoted = False
        for ch in row:
            if ch == "+":
                promoted = True
                continue
            if ch.isdigit():
                file -= int(ch)
                promoted = False
                continue
            letter = ch.upper()
            if letter not in SFEN_TO_MARU:
                raise ValueError(f"SFEN の駒文字が不明です: {ch}")
            owner = "black" if ch.isupper() else "white"
            cells[(file, rank)] = (SFEN_TO_MARU[letter], owner)
            file -= 1
            promoted = False
    hands: dict = {"black": {}, "white": {}}
    if hand_text != "-":
        digits = ""
        for ch in hand_text:
            if ch.isdigit():
                digits += ch
                continue
            count = int(digits) if digits else 1
            digits = ""
            owner = "black" if ch.isupper() else "white"
            kind = ch.upper()
            if kind not in HAND_TYPES:
                raise ValueError(f"持ち駒の文字が不明です: {ch}")
            hands[owner][kind] = hands[owner].get(kind, 0) + count
    return MaruPosition(cells=cells, hands=hands, side_to_move=side)


# {
#   "責務": {"maru_move_to_usi": "まるの手を USI の指し手文字列へ変換する"},
#   "処理": ["打ちなら 'P*5e' の形、移動なら '7g7f' の形にする", "成りなら末尾に + を付ける"],
#   "引数": {"move": "まるの手"},
#   "戻り値": {"usi": "USI の指し手文字列"}
# }
def maru_move_to_usi(move: Move) -> str:
    def square(sq: tuple[int, int]) -> str:
        file, rank = sq
        return f"{file}{chr(ord('a') + rank - 1)}"

    if move.source is None:
        return f"{move.drop}*{square(move.target)}"
    promo = "+" if move.promote else ""
    return f"{square(move.source)}{square(move.target)}{promo}"


# {
#   "責務": {"position_sfen_from_tokens": "USI の position 命令の引数から、Core の SFEN を作る（手は Core で適用する）"},
#   "処理": [
#     "startpos か sfen の形式を読む",
#     "moves の後ろの各手を Core の apply で順に適用する",
#     "どれかが不正なら ValueError にする"
#   ],
#   "引数": {
#     "core": "Core 判定器",
#     "tokens": "position 命令の引数（例: startpos moves 7g7f）"
#   },
#   "戻り値": {"sfen": "適用後の Core の SFEN"},
#   "エラー": {"ValueError": "形式が不正、または不正な手が含まれるとき"}
# }
def position_sfen_from_tokens(core: CoreJudge, tokens: list[str]) -> str:
    if not tokens:
        raise ValueError("position 命令には startpos か sfen が必要です")
    if tokens[0] == "startpos":
        sfen = STARTPOS_SFEN
        rest = tokens[1:]
    elif tokens[0] == "sfen":
        if len(tokens) < 5:
            raise ValueError("position sfen は 4 項目の SFEN が必要です")
        sfen = " ".join(tokens[1:5])
        rest = tokens[5:]
    else:
        raise ValueError(f"position の形式が不明です: {tokens[0]}")
    if rest:
        if rest[0] != "moves":
            raise ValueError("position の後ろは moves だけを受け付けます")
        for usi in rest[1:]:
            applied = core.apply(sfen, usi)
            if applied is None:
                raise ValueError(f"Core が不正な手を拒否しました: {usi}")
            sfen = applied
    return sfen
