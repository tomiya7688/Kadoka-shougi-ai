#!/usr/bin/env python3
"""番犬ヌーヌーの合法手の出所（C++ core の kadoka_banken_nunu_legal を呼ぶ、標準ライブラリのみ）。

Python 側には合法手の生成が無いため、局面と指し手の適用・合法手の列挙は C++ 実行ファイルに任せます。
USI の position コマンドと同じ語を渡し、結果の SFEN と合法手を受け取ります。
"""

from __future__ import annotations

import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

# 1 回の問い合わせの待ち時間（秒）。正常な応答は即座に返る。
QUERY_TIMEOUT_S = 10.0


# {
#   "責務": {"LegalPosition": "局面の SFEN と、その局面の合法手（USI の文字列）を保持する"},
#   "フィールド": {"sfen": "指し手を適用した後の局面（SFEN）", "moves": "合法手の USI の文字列の列。合法手が無ければ空"},
#   "補足": ["不変（frozen）にして、呼び出し側で書き換えられないようにする"]
# }
@dataclass(frozen=True)
class LegalPosition:
    sfen: str
    moves: tuple[str, ...]


# {
#   "責務": {"LegalMoveError": "合法手の問い合わせが失敗したことを表す"},
#   "補足": ["不正な局面・不正な手・実行ファイルの起動失敗・タイムアウトを含む"]
# }
class LegalMoveError(RuntimeError):
    pass


# {
#   "責務": {"LegalMoveSource": "C++ の kadoka_banken_nunu_legal を呼び、局面の SFEN と合法手を得る"},
#   "フィールド": {"binary": "kadoka_banken_nunu_legal の実行ファイルのパス"},
#   "処理": ["USI の position の語を引数として実行する", "標準出力の 1 行を SFEN と合法手に分ける"],
#   "副作用": {"子プロセス": "問い合わせごとに実行ファイルを 1 回起動する（シェルは経由しない）"},
#   "エラー": {"LegalMoveError": "終了コードが 0 以外、出力が読めない、起動できない、時間切れ"}
# }
class LegalMoveSource:
    # {
    #   "責務": {"__init__": "実行ファイルのパスを保持する"},
    #   "引数": {"binary": "kadoka_banken_nunu_legal の実行ファイルのパス"},
    #   "戻り値": [],
    #   "副作用": {"なし": "起動はしない"}
    # }
    def __init__(self, binary: Path) -> None:
        self.binary = binary

    # {
    #   "責務": {"query": "position の語から、その局面の SFEN と合法手を得る"},
    #   "処理": [
    #     "語を引数の列として実行ファイルへ渡す",
    #     "終了コードが 0 でなければ標準エラーの内容を添えて失敗にする",
    #     "標準出力の 1 行をタブで SFEN と合法手に分け、空白で手の列にする"
    #   ],
    #   "引数": {"position_tokens": "USI の position の後ろの語（例: [\"startpos\", \"moves\", \"7g7f\"]）"},
    #   "戻り値": {"position": "SFEN と合法手を持つ LegalPosition"},
    #   "エラー": {"LegalMoveError": "起動失敗・時間切れ・終了コードの誤り・出力の形式の誤り"}
    # }
    def query(self, position_tokens: Sequence[str]) -> LegalPosition:
        argv = [str(self.binary), *position_tokens]
        try:
            proc = subprocess.run(
                argv,
                capture_output=True,
                text=True,
                timeout=QUERY_TIMEOUT_S,
                check=False,
            )
        except (OSError, subprocess.TimeoutExpired) as error:
            raise LegalMoveError(f"合法手の問い合わせに失敗しました: {error}") from error
        if proc.returncode != 0:
            detail = proc.stderr.strip() or f"終了コード {proc.returncode}"
            raise LegalMoveError(detail)
        lines = proc.stdout.splitlines()
        if len(lines) != 1:
            raise LegalMoveError("合法手の出力は 1 行である必要があります")
        sfen, separator, moves_text = lines[0].partition("\t")
        if not separator or not sfen:
            raise LegalMoveError("合法手の出力の形式が不正です")
        return LegalPosition(sfen=sfen, moves=tuple(moves_text.split()))
