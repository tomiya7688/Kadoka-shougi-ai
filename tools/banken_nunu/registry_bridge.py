#!/usr/bin/env python3
"""番犬ヌーヌーの Python 側の bridge。kadoka_banken_nunu_bridge の opening 動作を呼び、定跡候補を受け取る（#509）。

実行ファイルは標準入力と標準出力で話す。局面の識別子を 1 行送ると、候補の行（USI TAB 信頼度 TAB 重み）が
並び、END の行で終わる。定跡 TSV の検査は実行ファイルが行い、不備があれば起動時に終了コード 1 で失敗する。
"""

from __future__ import annotations

import subprocess
from pathlib import Path
from typing import NamedTuple, Sequence

# 定跡候補 1 件（USI の着手・信頼度・重み）。実行ファイルの出力の 1 行に対応する。
# {
#   "責務": {"OpeningBridgeCandidate": "定跡候補 1 件を、USI の着手・信頼度・重みの組で表す"},
#   "フィールド": {
#     "usi": "候補の着手（USI 形式）",
#     "confidence": "信頼度（0 以上 1 以下）",
#     "weight": "重み（0 以上）"
#   }
# }
class OpeningBridgeCandidate(NamedTuple):
    usi: str
    confidence: float
    weight: float


# kadoka_banken_nunu_bridge を opening の動作で起動し、局面の識別子ごとに定跡候補を問い合わせる。
# {
#   "責務": {"OpeningBridge": "実行ファイルの opening 動作を起動し、局面の識別子から定跡候補を得る"},
#   "フィールド": {"_process": "起動した実行ファイルの子プロセス"},
#   "副作用": ["子プロセスを起動する（close で終了を待つ）"],
#   "補足": ["問い合わせは 1 件ずつ順に行う（同じ子プロセスを使い回す）", "with 文で使うと確実に閉じられる"]
# }
class OpeningBridge:
    # {
    #   "責務": {"__init__": "定跡 TSV を読ませて実行ファイルを起動する"},
    #   "処理": ["実行ファイルを opening と定跡のパスで起動する", "標準入力・標準出力・標準エラーをパイプにする"],
    #   "引数": {"binary": "kadoka_banken_nunu_bridge の実行ファイルのパス", "book": "定跡 TSV のパス"},
    #   "副作用": ["子プロセスを起動する"],
    #   "エラー": {"OSError": "実行ファイルを起動できない時"}
    # }
    def __init__(self, binary: Path, book: Path) -> None:
        self._process = subprocess.Popen(
            [str(binary), "opening", str(book)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )

    # {
    #   "責務": {"candidates": "局面の識別子を 1 件送り、その局面の定跡候補を登録順に返す"},
    #   "処理": [
    #     "識別子が空で、タブや改行を含まないかを確かめる",
    #     "子プロセスが生きていることを確かめ、識別子を 1 行送る",
    #     "END の行まで候補の行を読み、USI・信頼度・重みに分ける"
    #   ],
    #   "引数": {"position_id": "定跡 TSV の局面の識別子"},
    #   "戻り値": {"candidates": "候補の組（定跡に無い局面は空の組）"},
    #   "副作用": ["子プロセスの標準入力へ書き、標準出力から読む"],
    #   "エラー": {
    #     "ValueError": "識別子が空、またはタブや改行を含む時",
    #     "RuntimeError": "子プロセスが終了した時（標準エラーの内容を含む）、または応答の形式が不正な時"
    #   }
    # }
    def candidates(self, position_id: str) -> tuple[OpeningBridgeCandidate, ...]:
        if not position_id or any(ch in position_id for ch in "\t\r\n"):
            raise ValueError("局面の識別子は空でなく、タブや改行を含まない必要があります")
        if self._process.poll() is not None:
            raise RuntimeError(self._dead_message())
        try:
            self._process.stdin.write(position_id + "\n")  # type: ignore[union-attr]
            self._process.stdin.flush()  # type: ignore[union-attr]
        except (BrokenPipeError, OSError) as error:
            raise RuntimeError(self._dead_message()) from error

        rows: list[OpeningBridgeCandidate] = []
        while True:
            line = self._process.stdout.readline()  # type: ignore[union-attr]
            if line == "":
                raise RuntimeError(self._dead_message())
            text = line.rstrip("\n")
            if text == "END":
                return tuple(rows)
            fields = text.split("\t")
            if len(fields) != 3:
                raise RuntimeError(f"候補の行の形式が不正です: {text}")
            rows.append(OpeningBridgeCandidate(fields[0], float(fields[1]), float(fields[2])))

    # {
    #   "責務": {"close": "標準入力を閉じ、子プロセスの終了を待って終了コードを返す"},
    #   "処理": ["標準入力を閉じる", "子プロセスの終了を待つ", "終了コードを返す"],
    #   "戻り値": {"returncode": "子プロセスの終了コード（0 は正常）"},
    #   "副作用": ["子プロセスを終了させて待つ"]
    # }
    def close(self) -> int:
        if self._process.stdin is not None and not self._process.stdin.closed:
            self._process.stdin.close()
        returncode = self._process.wait()
        if self._process.stdout is not None:
            self._process.stdout.close()
        if self._process.stderr is not None:
            self._process.stderr.close()
        return returncode

    # {
    #   "責務": {"__enter__": "with 文に入る時に自分自身を返す"},
    #   "戻り値": {"bridge": "自分自身"}
    # }
    def __enter__(self) -> "OpeningBridge":
        return self

    # {
    #   "責務": {"__exit__": "with 文を出る時に子プロセスを閉じる"},
    #   "引数": {"exc_type": "例外の型（無ければ None）", "exc": "例外（無ければ None）", "tb": "トレースバック（無ければ None）"},
    #   "副作用": ["子プロセスを閉じて待つ"]
    # }
    def __exit__(self, exc_type: object, exc: object, tb: object) -> None:
        self.close()

    # 子プロセスが終了した時の理由（標準エラーの内容）を含む文言を作る。
    # {
    #   "責務": {"_dead_message": "子プロセスが応答しない時の失敗の文言を作る"},
    #   "処理": ["子プロセスの終了を待って終了コードを得る", "標準エラーの内容を読む", "両方を含む文言にする"],
    #   "戻り値": {"message": "失敗の理由の文言"},
    #   "副作用": ["子プロセスの標準エラーを読む（終了していなければ終了を待つ）"]
    # }
    def _dead_message(self) -> str:
        returncode = self._process.wait()
        detail = self._process.stderr.read() if self._process.stderr is not None else ""  # type: ignore[union-attr]
        return f"kadoka_banken_nunu_bridge が応答しません（終了コード {returncode}）: {detail.strip()}"
