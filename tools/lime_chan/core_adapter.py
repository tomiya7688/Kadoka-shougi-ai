"""トレーニングセンターのライムちゃん（#310）の Core adapter。C++ の lime_core_cli を 1 つのプロセスとして動かし、合法手・適用・終局判定・探索を Python から呼ぶ（Issue #310、#217）。"""

from __future__ import annotations

import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

# 通信の区切り（SFEN は空白を含むので、語の区切りはタブにする）。
FIELD_SEP = "\t"
# 応答の失敗を示す接頭辞。
ERROR_PREFIX = "ERR"
# 評価関数の既定の spec（Core の kDefaultEvalSpec と同じ値）。
DEFAULT_EVAL_SPEC = "material=1,king_safety=1"
# 特徴量の評価項目の順（lime_core_cli の features と同じ）。
FEATURE_TERMS = ("material", "king_safety", "mobility", "piece_square", "pawn_advance", "hanging_piece")


# {
#   "責務": {"CoreAdapterError": "Core の実行ファイルの起動・通信・応答の失敗を示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CoreAdapterError": "起動できない、応答が ERR、または応答の形式が想定外のとき送出される"}
# }
class CoreAdapterError(RuntimeError):
    pass


# {
#   "責務": {"SearchProbe": "1 回の αβ探索の結果（最善手・評価値・完了した深さ・ノード数）を保持する"},
#   "フィールド": {
#     "bestmove": "最善手の USI 文字列（合法手が無ければ resign）",
#     "score": "最善手の評価値（手番側の視点、センチポーン）",
#     "depth_reached": "完了した最大の深さ",
#     "nodes": "探索したノード数"
#   }
# }
@dataclass(frozen=True)
class SearchProbe:
    bestmove: str
    score: int
    depth_reached: int
    nodes: int


# {
#   "責務": {"sfen_position_id": "SFEN から手数を除き、同一局面の識別子を作る"},
#   "処理": ["空白で分ける", "先頭 3 項目（盤面・手番・持ち駒）を取る", "空白で連結する"],
#   "引数": {"sfen": "SFEN 文字列（手数を含んでもよい）"},
#   "戻り値": {"position_id": "手数を除いた局面の識別子"},
#   "エラー": {"ValueError": "盤面・手番・持ち駒の 3 項目が無いとき"}
# }
def sfen_position_id(sfen: str) -> str:
    parts = sfen.split()
    if len(parts) < 3:
        raise ValueError("SFEN には盤面・手番・持ち駒の 3 項目が必要です")
    return " ".join(parts[:3])


# {
#   "責務": {"mirror_sfen": "盤面を左右反転した SFEN を作る（将棋の規則は左右対称なので、合法性は保たれる）"},
#   "処理": ["盤面の各段を、マス目の列（空マス・駒・成り駒）に分ける", "列を逆順にする", "連続する空マスを数字にまとめ直す", "盤面だけを置き換える"],
#   "引数": {"sfen": "SFEN 文字列"},
#   "戻り値": {"mirrored": "左右反転した SFEN（手番・持ち駒・手数はそのまま）"},
#   "エラー": {"ValueError": "盤面の段の数が 9 でないとき"}
# }
def mirror_sfen(sfen: str) -> str:
    parts = sfen.split()
    ranks = parts[0].split("/")
    if len(ranks) != 9:
        raise ValueError("盤面の段の数は 9 でなければなりません")
    mirrored_ranks = []
    for rank in ranks:
        cells: list[str] = []
        index = 0
        while index < len(rank):
            char = rank[index]
            if char.isdigit():
                cells.extend(["1"] * int(char))
                index += 1
            elif char == "+":
                cells.append(rank[index : index + 2])
                index += 2
            else:
                cells.append(char)
                index += 1
        cells.reverse()
        text = ""
        run = 0
        for cell in cells:
            if cell == "1":
                run += 1
                continue
            if run:
                text += str(run)
                run = 0
            text += cell
        if run:
            text += str(run)
        mirrored_ranks.append(text)
    parts[0] = "/".join(mirrored_ranks)
    return " ".join(parts)


# {
#   "責務": {"CoreAdapter": "lime_core_cli を 1 つの子プロセスとして保ち、合法手・適用・終局判定・探索を呼ぶ"},
#   "処理": ["コマンドを 1 行ずつ送り、応答を 1 行ずつ読む", "ERR の応答は例外にする", "使い終わったら終了させる"],
#   "フィールド": {"binary": "lime_core_cli の実行ファイルの場所", "_process": "子プロセス（閉じた後は None）"},
#   "副作用": ["子プロセスを起動する（close で終了する）"],
#   "エラー": {"CoreAdapterError": "起動・通信・応答の失敗"}
# }
class CoreAdapter:
    def __init__(self, binary: str | Path) -> None:
        self.binary = str(binary)
        try:
            self._process = subprocess.Popen(
                [self.binary],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                bufsize=1,
            )
        except OSError as error:
            raise CoreAdapterError(f"lime_core_cli を起動できません: {self.binary} ({error})") from error

    # {
    #   "責務": {"_request": "コマンドの語を 1 行にして送り、応答の 1 行を返す"},
    #   "処理": ["語をタブで連結して送る", "応答を 1 行読む", "ERR の応答は例外にする"],
    #   "引数": {"fields": "コマンドの語（先頭がコマンド名）"},
    #   "戻り値": {"response": "応答の 1 行"},
    #   "エラー": {"CoreAdapterError": "子プロセスが終了している、または応答が ERR のとき"}
    # }
    def _request(self, fields: Sequence[str]) -> str:
        if self._process is None or self._process.poll() is not None:
            raise CoreAdapterError("lime_core_cli が動いていません")
        for field in fields:
            if "\t" in field or "\n" in field:
                raise CoreAdapterError("語にタブや改行を含めることはできません")
        self._process.stdin.write(FIELD_SEP.join(fields) + "\n")
        self._process.stdin.flush()
        response = self._process.stdout.readline()
        if not response:
            raise CoreAdapterError("lime_core_cli が応答しません: " + self._process.stderr.read())
        response = response.rstrip("\n")
        if response.startswith(ERROR_PREFIX):
            raise CoreAdapterError(response)
        return response

    # {
    #   "責務": {"legal_moves": "局面の合法手を USI の文字列の一覧にする（整列済み）"},
    #   "処理": ["legal を送る", "none なら空の一覧にする", "空白で分ける"],
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"moves": "合法手の USI 文字列の一覧（手が無ければ空）"},
    #   "エラー": {"CoreAdapterError": "通信または SFEN の失敗"}
    # }
    def legal_moves(self, sfen: str) -> list[str]:
        response = self._request(["legal", sfen])
        return [] if response == "none" else response.split(" ")

    # {
    #   "責務": {"apply": "合法手を 1 手適用した局面の SFEN を返す"},
    #   "引数": {"sfen": "局面の SFEN", "move": "USI の着手（合法手であること）"},
    #   "戻り値": {"child": "適用後の SFEN"},
    #   "エラー": {"CoreAdapterError": "着手が合法手でないとき、または通信の失敗"}
    # }
    def apply(self, sfen: str, move: str) -> str:
        return self._request(["apply", sfen, move])

    # {
    #   "責務": {"terminal": "局面の終局の事実を返す（局面だけで決まるもの）"},
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"status": "ongoing、checkmate:勝者、no_legal_moves:敗者 のいずれか"},
    #   "エラー": {"CoreAdapterError": "通信または SFEN の失敗"}
    # }
    def terminal(self, sfen: str) -> str:
        return self._request(["terminal", sfen])

    # {
    #   "責務": {"is_terminal": "局面が終局か（ongoing 以外か）を返す"},
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"terminal": "終局なら True"},
    #   "エラー": {"CoreAdapterError": "通信または SFEN の失敗"}
    # }
    def is_terminal(self, sfen: str) -> bool:
        return self.terminal(sfen) != "ongoing"

    # {
    #   "責務": {"check": "SFEN を Core の局面として読めるかを返す（変換後の局面の合法性の検査に使う）"},
    #   "引数": {"sfen": "局面の SFEN"},
    #   "戻り値": {"valid": "読めれば True"}
    # }
    def check(self, sfen: str) -> bool:
        try:
            return self._request(["check", sfen]) == "ok"
        except CoreAdapterError:
            return False

    # {
    #   "責務": {"search": "αβ探索で最善手と評価値を求める（同じ入力なら同じ結果）"},
    #   "処理": ["深さ・ノード上限・評価関数の spec を送る", "応答を 4 項目に分けて SearchProbe にする"],
    #   "引数": {
    #     "sfen": "局面の SFEN",
    #     "depth": "探索の深さ（1 以上）",
    #     "nodes": "ノード上限（1 以上）",
    #     "spec": "評価関数の spec（省略時は既定）"
    #   },
    #   "戻り値": {"probe": "SearchProbe"},
    #   "エラー": {"CoreAdapterError": "通信失敗、または応答の形式が想定外のとき"}
    # }
    def search(self, sfen: str, depth: int, nodes: int, spec: str = DEFAULT_EVAL_SPEC) -> SearchProbe:
        response = self._request(["search", sfen, str(depth), str(nodes), spec])
        items = response.split(" ")
        if len(items) != 4:
            raise CoreAdapterError("探索の応答の形式が想定外です: " + response)
        return SearchProbe(bestmove=items[0], score=int(items[1]), depth_reached=int(items[2]), nodes=int(items[3]))

    # {
    #   "責務": {"features": "各合法手を指した後の局面の評価項目 6 つの値を求める（学習の特徴量。手番は指した後の相手側の視点）"},
    #   "引数": {"sfen": "局面"},
    #   "戻り値": {"table": "着手（USI）から 6 項目の値の tuple への対応。合法手が無ければ空"},
    #   "エラー": {"CoreAdapterError": "応答の形式が想定外のとき"}
    # }
    def features(self, sfen: str) -> dict[str, tuple[int, ...]]:
        response = self._request(["features", sfen])
        if response == "none":
            return {}
        table: dict[str, tuple[int, ...]] = {}
        for item in response.split(" "):
            move, _, values = item.partition(":")
            numbers = tuple(int(value) for value in values.split(","))
            if len(numbers) != len(FEATURE_TERMS):
                raise CoreAdapterError("特徴量の応答の形式が想定外です: " + item)
            table[move] = numbers
        return table

    # {
    #   "責務": {"close": "子プロセスを終了させる"},
    #   "処理": ["quit を送る", "終了を待つ（待てなければ強制終了する）", "入出力の管を閉じる"],
    #   "副作用": ["子プロセスを終了する"]
    # }
    def close(self) -> None:
        if self._process is None:
            return
        try:
            if self._process.poll() is None:
                self._process.stdin.write("quit\n")
                self._process.stdin.flush()
                self._process.wait(timeout=10)
        except (OSError, subprocess.TimeoutExpired):
            self._process.kill()
            self._process.wait()
        finally:
            for stream in (self._process.stdin, self._process.stdout, self._process.stderr):
                if stream is not None:
                    stream.close()
            self._process = None

    # {
    #   "責務": {"__enter__": "with 文で使うため、自分自身を返す"},
    #   "戻り値": {"adapter": "この Core adapter"}
    # }
    def __enter__(self) -> "CoreAdapter":
        return self

    # {
    #   "責務": {"__exit__": "with 文を抜けるとき子プロセスを閉じる"},
    #   "副作用": ["子プロセスを終了する"]
    # }
    def __exit__(self, *_exc: object) -> None:
        self.close()
