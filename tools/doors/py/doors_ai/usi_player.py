"""外部 USI エンジンを対局相手にする接続口。不気味な種（#319）の未実装の間は、この口で同条件の対局を行う。

USI の手を Doors の行動番号へ変換し、合法手に無い手は例外にする（変換の誤りを対局で隠さない）。
"""

from __future__ import annotations

import subprocess
from typing import Any, Dict, List, Optional

from doors_ai.core import DROP_OFFSET, SQUARES

# 持駒の文字と持駒番号（歩 香 桂 銀 金 角 飛 の順。core.hand_slot と同じ）
HAND_LETTERS = {"P": 0, "L": 1, "N": 2, "S": 3, "G": 4, "B": 5, "R": 6}


# {
#   "責務": {"usi_square_index": "USI のマス（例 7g）を盤インデックス（(筋-1)*9+(段-1)）へ変換する"},
#   "処理": ["筋の数字と段の英字を読む", "盤インデックスを求める"],
#   "引数": {"text": "2 文字のマス"},
#   "戻り値": {"index": "0〜80"},
#   "副作用": "なし",
#   "エラー": {"ValueError": "マスの形式が不正"}
# }
def usi_square_index(text: str) -> int:
    if len(text) != 2 or not text[0].isdigit() or not ("a" <= text[1] <= "i"):
        raise ValueError(f"マスの形式が不正です: {text}")
    file = int(text[0])
    rank = ord(text[1]) - ord("a") + 1
    if not (1 <= file <= 9):
        raise ValueError(f"筋が範囲外です: {text}")
    return (file - 1) * 9 + (rank - 1)


# {
#   "責務": {"usi_move_to_action": "USI の指し手を Doors の行動番号へ変換する"},
#   "処理": [
#     "駒打ち（P*5e）は移動先と持駒番号から DROP_OFFSET 以降の番号を作る",
#     "盤上の手は移動元・移動先・成りから番号を作る（core.move_to_action_index と同じ式）"
#   ],
#   "引数": {"move": "USI の指し手（例 7g7f、2b3a+、P*5e）"},
#   "戻り値": {"index": "行動番号"},
#   "副作用": "なし",
#   "エラー": {"ValueError": "指し手の形式が不正"}
# }
def usi_move_to_action(move: str) -> int:
    if len(move) == 4 and move[1] == "*":
        slot = HAND_LETTERS.get(move[0])
        if slot is None:
            raise ValueError(f"駒打ちの駒が不正です: {move}")
        return DROP_OFFSET + usi_square_index(move[2:4]) * 7 + slot
    if len(move) not in (4, 5):
        raise ValueError(f"指し手の形式が不正です: {move}")
    promote = 1 if len(move) == 5 and move[4] == "+" else 0
    source = usi_square_index(move[0:2])
    target = usi_square_index(move[2:4])
    return (source * SQUARES + target) * 2 + promote


# {
#   "責務": {"UsiEngine": "外部 USI エンジンを子プロセスとして動かし、局面ごとに 1 手を得る"},
#   "フィールド": {"proc": "subprocess.Popen", "nodes": "go の nodes 指定（既定 1）"}
# }
class UsiEngine:
    # {
    #   "責務": {"__init__": "エンジンを起動し、usi と isready を済ませる"},
    #   "処理": ["実行ファイルを起動する", "usi を送り usiok を待つ", "isready を送り readyok を待つ"],
    #   "引数": {"command": "実行ファイルと引数の一覧", "nodes": "1 手ごとの探索ノード数"},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "USI エンジンを 1 つ起動する"},
    #   "エラー": {"RuntimeError": "応答が来ない、または終了した"}
    # }
    def __init__(self, command: List[str], nodes: int = 1) -> None:
        self.nodes = nodes
        self.proc = subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1
        )
        self._send("usi")
        self._wait_for("usiok")
        self._send("isready")
        self._wait_for("readyok")

    # {
    #   "責務": {"_send": "1 行をエンジンへ送る"},
    #   "処理": ["標準入力へ書き、フラッシュする"],
    #   "引数": {"line": "送る行"},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "エンジンへ書く"}
    # }
    def _send(self, line: str) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    # {
    #   "責務": {"_wait_for": "指定の行が来るまで読む"},
    #   "処理": ["1 行ずつ読み、指定の語で始まる行で止める"],
    #   "引数": {"word": "待つ行の先頭の語"},
    #   "戻り値": {"line": "一致した行"},
    #   "副作用": "なし",
    #   "エラー": {"RuntimeError": "読めなくなった"}
    # }
    def _wait_for(self, word: str) -> str:
        assert self.proc.stdout is not None
        while True:
            line = self.proc.stdout.readline()
            if not line:
                raise RuntimeError(f"USI エンジンが終了しました（{word} を待ち）")
            if line.startswith(word):
                return line.strip()

    # {
    #   "責務": {"choose_index": "局面の SFEN から 1 手を求め、行動番号にする"},
    #   "処理": ["position sfen を送る", "go nodes を送る", "bestmove を読み、合法手に含まれることを確かめて番号にする"],
    #   "引数": {"record": "doors_tool の局面レコード（sfen と legal を含む）"},
    #   "戻り値": {"index": "行動番号。合法手が無ければ -1"},
    #   "副作用": {"プロセス": "エンジンへ問い合わせる"},
    #   "エラー": {"RuntimeError": "bestmove が合法手に無い（変換または相手の不正）"}
    # }
    def choose_index(self, record: Dict[str, Any]) -> int:
        if not record["legal"]:
            return -1
        self._send(f"position sfen {record['sfen']}")
        self._send(f"go nodes {self.nodes}")
        line = self._wait_for("bestmove")
        move = line.split()[1]
        if move in ("resign", "none"):
            return -1
        index = usi_move_to_action(move)
        if index not in record["legal"]:
            raise RuntimeError(f"USI の指し手が合法手にありません: {move} ({index})")
        return index

    # {
    #   "責務": {"close": "エンジンを終了する"},
    #   "処理": ["quit を送り、プロセスの終了を待つ"],
    #   "引数": {},
    #   "戻り値": [],
    #   "副作用": {"プロセス": "エンジンを終了する"}
    # }
    def close(self) -> None:
        try:
            self._send("quit")
        except (BrokenPipeError, OSError):
            pass
        self.proc.wait(timeout=10)
