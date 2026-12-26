#!/usr/bin/env python3
"""番犬ヌーヌーを USI エンジンとして対局に出す入口（標準ライブラリのみ）。

局面の追跡と合法手の確認は LegalMoveSource（C++ core）に任せます。
着手の選び方は chooser として差し込みます。chooser が返した手が合法手でなければ投了します。
専門モデルの chooser と fallback の統合（engine.py）は未実装のため、この入口は chooser を受け取る部品です（#514）。
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path
from typing import Callable, Iterable, Optional, TextIO

from legal_moves import LegalMoveError, LegalMoveSource, LegalPosition

# 着手を選ぶ関数。局面を受け、選んだ USI の手を返す。選べない時は None を返す。
Chooser = Callable[[LegalPosition], Optional[str]]

# 投了の応答。合法な手を選べない時に使う。
RESIGN = "resign"

# {
#   "責務": {"BankenUsiSession": "USI の応答を作り、局面の追跡と着手の確認を行う"},
#   "フィールド": {
#     "source": "合法手の出所（C++ core の実行ファイルを呼ぶ LegalMoveSource）",
#     "chooser": "着手を選ぶ関数（局面 → USI の手・選べない時は None）",
#     "position_tokens": "現在の局面を作った position の語（既定は startpos）",
#     "current": "現在の局面の SFEN と合法手。未取得の時は None"
#   },
#   "処理": ["position で局面を更新する", "go で合法手の中から chooser の手を選ぶ", "合法手でなければ投了する"],
#   "副作用": {"source": "問い合わせで子プロセスを起動する", "標準出力・標準エラー": "USI の応答と報告を出す"},
#   "補足": ["不正な position は前の局面を保つ（USI の既定の扱いに合わせる）", "setoption・usinewgame・stop は無視する"]
# }
class BankenUsiSession:
    # {
    #   "責務": {"__init__": "合法手の出所と着手の選び方を保持し、初期局面を未取得の状態にする"},
    #   "引数": {"source": "合法手の出所", "chooser": "着手を選ぶ関数"},
    #   "戻り値": [],
    #   "副作用": {"なし": "問い合わせはまだ行わない"}
    # }
    def __init__(self, source: LegalMoveSource, chooser: Chooser) -> None:
        self.source = source
        self.chooser = chooser
        self.position_tokens: list[str] = ["startpos"]
        self.current: LegalPosition | None = None

    # {
    #   "責務": {"_refresh": "現在の position の語から、局面と合法手を取り直す"},
    #   "処理": ["position_tokens を問い合わせる", "結果を current に入れる"],
    #   "戻り値": {"position": "取得した LegalPosition"},
    #   "エラー": {"LegalMoveError": "問い合わせが失敗した場合（呼び出し側で扱う）"}
    # }
    def _refresh(self) -> LegalPosition:
        position = self.source.query(self.position_tokens)
        self.current = position
        return position

    # {
    #   "責務": {"set_position": "position コマンドの語を読み、局面を更新する"},
    #   "処理": [
    #     "新しい語の列で局面を問い合わせる",
    #     "成功したら語の列と局面を差し替える",
    #     "失敗したら前の局面を保ち、標準エラーに報告する"
    #   ],
    #   "引数": {"tokens": "position コマンドの後ろの語の列", "err": "報告を書く先"},
    #   "戻り値": {"ok": "局面を更新できたら True"},
    #   "副作用": {"position_tokens・current": "成功時だけ差し替える"},
    #   "エラー": {"不正な局面": "問い合わせが失敗すると前の局面を保つ"}
    # }
    def set_position(self, tokens: list[str], err: TextIO) -> bool:
        previous_tokens = self.position_tokens
        previous_current = self.current
        self.position_tokens = tokens
        try:
            self._refresh()
        except LegalMoveError as error:
            self.position_tokens = previous_tokens
            self.current = previous_current
            print(f"position を読めませんでした: {error}", file=err)
            return False
        return True

    # {
    #   "責務": {"choose_move": "現在の局面で着手を 1 つ決め、USI の bestmove の手にする"},
    #   "処理": [
    #     "現在の局面が未取得なら取り直す。失敗したら投了する",
    #     "合法手が無ければ投了する",
    #     "chooser の手が合法手に含まれるなら、その手を返す",
    #     "そうでなければ投了する"
    #   ],
    #   "戻り値": {"move": "bestmove に続ける USI の手（合法手か resign）"},
    #   "副作用": {"source": "局面が未取得の時だけ問い合わせる"},
    #   "エラー": {"選べない・不正な手": "投了を返す（合法でない手は決して返さない）"}
    # }
    def choose_move(self) -> str:
        try:
            position = self.current if self.current is not None else self._refresh()
        except LegalMoveError:
            return RESIGN
        if not position.moves:
            return RESIGN
        chosen = self.chooser(position)
        if chosen is None or chosen not in position.moves:
            return RESIGN
        return chosen

    # {
    #   "責務": {"serve": "USI のコマンドを 1 行ずつ読み、応答を書く"},
    #   "処理": [
    #     "usi・isready に応答する",
    #     "position で局面を更新する",
    #     "go で着手を返す",
    #     "quit で終了する。未知のコマンドは無視する"
    #   ],
    #   "引数": {"lines": "標準入力の行", "out": "応答を書く先", "err": "報告を書く先"},
    #   "戻り値": {"exit_code": "正常終了は 0"},
    #   "副作用": {"out": "応答を出して flush する", "err": "不正な position を報告する"}
    # }
    def serve(self, lines: Iterable[str], out: TextIO, err: TextIO) -> int:
        for raw in lines:
            tokens = raw.split()
            if not tokens:
                continue
            command = tokens[0]
            if command == "usi":
                out.write("id name BankenNunu\nid author Tomiya\nusiok\n")
                out.flush()
            elif command == "isready":
                out.write("readyok\n")
                out.flush()
            elif command == "position":
                self.set_position(tokens[1:], err)
            elif command == "go":
                out.write(f"bestmove {self.choose_move()}\n")
                out.flush()
            elif command == "quit":
                return 0
        return 0


# 着手を選ばず None を返す既定の chooser。専門モデルと縄張りの供給元が未接続の間に使う（依存: #508、#202）。
# {
#   "責務": {"_resign_chooser": "着手を選ばず、USI 入口に投了させる"},
#   "引数": {"position": "局面（使わない）"},
#   "戻り値": {"move": "常に None（投了）"},
#   "補足": ["仮の動作（#514）。FullEngineChooser を差し込めば置き換わる"]
# }
def _resign_chooser(position: LegalPosition) -> Optional[str]:
    return None


# USI エンジンとして起動する入口。標準入力の USI コマンドを読み、標準出力へ応答する。
# {
#   "責務": {"main": "引数から合法手の実行ファイルを受け取り、USI の対局を 1 局分の入出力で動かす"},
#   "引数": {
#     "argv": "コマンドライン引数（--legal に kadoka_banken_nunu_legal のパスを渡す）",
#     "stdin": "USI コマンドを読む入力",
#     "stdout": "USI の応答を書く出力",
#     "stderr": "報告を書く先"
#   },
#   "戻り値": {"exit_code": "正常終了は 0、引数が不正なら 2（argparse の既定）"},
#   "処理": [
#     "--legal の実行ファイルを LegalMoveSource として用意する",
#     "chooser は未接続の既定（投了）を使い、未接続である旨を標準エラーに 1 回書く",
#     "BankenUsiSession.serve で入出力を処理する"
#   ],
#   "副作用": {"stderr": "未接続の報告を 1 回書く", "子プロセス": "局面の問い合わせごとに実行ファイルを起動する"}
# }
def main(argv: list[str], stdin: TextIO, stdout: TextIO, stderr: TextIO) -> int:
    parser = argparse.ArgumentParser(description="番犬ヌーヌーの USI 入口（#514）")
    parser.add_argument("--legal", required=True, type=Path, help="kadoka_banken_nunu_legal の実行ファイル")
    args = parser.parse_args(argv)
    print(
        "専門モデルと縄張りの供給元は未接続のため、着手は常に投了します（依存: #508、#202）",
        file=stderr,
    )
    session = BankenUsiSession(LegalMoveSource(args.legal), _resign_chooser)
    return session.serve(stdin, stdout, stderr)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:], sys.stdin, sys.stdout, sys.stderr))
