#!/usr/bin/env python3
"""Core の GameJudge（C++）を、かどかの接続点（CoreOracle）として使う。

C++ の kadoka_core_oracle を子プロセスで起動し、行単位の問い合わせで合法手・受理判定・手の適用・終局判定を受ける。
履歴（千日手・連続王手・持将棋）は C++ 側の GameJudge が持つ。盤面を変えるのは Core だけで、Python 側は SFEN 文字列を渡すだけ。
"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

from kadoka_core import KadokaError

# 平手の開始局面の SFEN。
STARTPOS_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
# 実行ファイルの場所を指定する環境変数名。
ORACLE_ENV = "KADOKA_CORE_ORACLE"


# {
#   "責務": {"find_oracle_binary": "kadoka_core_oracle の実行ファイルの場所を探す"},
#   "処理": ["環境変数 KADOKA_CORE_ORACLE を見る", "無ければリポジトリ直下の build 系ディレクトリを探す"],
#   "引数": {"hint": "明示するパス。無ければ None"},
#   "戻り値": {"path": "実行ファイルのパス"},
#   "エラー": {"KadokaError": "見つからないとき（ビルド手順を示す）"}
# }
def find_oracle_binary(hint: str | None = None) -> str:
    candidates = [hint, os.environ.get(ORACLE_ENV)]
    root = Path(__file__).resolve().parents[2]
    candidates += [str(root / name / "kadoka_core_oracle") for name in ("build", "build-release", "out")]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return candidate
    raise KadokaError(f"kadoka_core_oracle が見つかりません。cmake --build <build> --target kadoka_core_oracle の後に {ORACLE_ENV} を指定してください")


# {
#   "責務": {"CoreProcessOracle": "C++ の GameJudge を子プロセスで使う CoreOracle。legal_moves・judge・next_sfen・outcome を提供する"},
#   "処理": ["問い合わせの前に at で現局面を合わせる", "局面が続きなら履歴を保ち、飛んだら履歴を捨てる"],
#   "フィールド": {"_proc": "子プロセス", "last_reason": "直近の outcome の理由（終局でなければ None）"},
#   "副作用": {"_proc": "子プロセスを起動し、close で終了する"},
#   "補足": "with 文で使うと終了時に子プロセスを閉じる"
# }
class CoreProcessOracle:
    # {
    #   "責務": {"__init__": "子プロセスを起動する"},
    #   "引数": {"binary": "実行ファイルのパス。None なら find_oracle_binary で探す"},
    #   "エラー": {"KadokaError": "実行ファイルが見つからないとき"}
    # }
    def __init__(self, binary: str | None = None) -> None:
        self._proc = subprocess.Popen([find_oracle_binary(binary)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.last_reason: str | None = None

    # {
    #   "責務": {"_ask": "1 行のコマンドを送り、1 行の返事を読む"},
    #   "引数": {"line": "コマンド"},
    #   "戻り値": {"reply": "返事（改行なし）"},
    #   "エラー": {"KadokaError": "子プロセスが終了している、または error 応答のとき"}
    # }
    def _ask(self, line: str) -> str:
        if self._proc.poll() is not None or self._proc.stdin is None or self._proc.stdout is None:
            raise KadokaError("Core の判定器プロセスが終了しています")
        self._proc.stdin.write(line + "\n")
        self._proc.stdin.flush()
        reply = self._proc.stdout.readline().rstrip("\n")
        if reply.startswith("error"):
            raise KadokaError(f"Core の判定器がエラーを返しました: {reply}")
        return reply

    # {
    #   "責務": {"_at": "判定器の現局面を指定の SFEN に合わせる"},
    #   "引数": {"sfen": "局面"},
    #   "副作用": {"_proc": "局面が違えば履歴を捨てて開始し直す"}
    # }
    def _at(self, sfen: str) -> None:
        self._ask(f"at {sfen}")

    # {
    #   "責務": {"legal_moves": "局面の合法手を USI で返す"},
    #   "引数": {"sfen": "局面"},
    #   "戻り値": {"moves": "USI の手の一覧"}
    # }
    def legal_moves(self, sfen: str) -> list[str]:
        self._at(sfen)
        return self._ask("legal").split()

    # {
    #   "責務": {"judge": "手が Core に受理されるかを返す"},
    #   "引数": {"sfen": "局面", "usi": "手"},
    #   "戻り値": {"accepted": "合法なら True。盤面は変えない"}
    # }
    def judge(self, sfen: str, usi: str) -> bool:
        self._at(sfen)
        return self._ask(f"judge {usi}") == "legal"

    # {
    #   "責務": {"next_sfen": "合法手を適用した次の局面を返す（履歴は Core が保つ）"},
    #   "引数": {"sfen": "局面", "usi": "手"},
    #   "戻り値": {"sfen": "次の局面"},
    #   "エラー": {"KadokaError": "手が非合法のとき"}
    # }
    def next_sfen(self, sfen: str, usi: str) -> str:
        self._at(sfen)
        reply = self._ask(f"apply {usi}")
        if not reply.startswith("ok "):
            raise KadokaError(f"Core が手を拒否しました: {usi}")
        return reply[3:]

    # {
    #   "責務": {"outcome": "現局面の終局を返す。千日手・連続王手・持将棋を含む"},
    #   "引数": {"sfen": "局面"},
    #   "戻り値": {"result": "None（続行）・black_win・white_win・draw"},
    #   "副作用": {"last_reason": "理由を更新する"}
    # }
    def outcome(self, sfen: str) -> str | None:
        self._at(sfen)
        reply = self._ask("outcome")
        if reply == "ongoing":
            self.last_reason = None
            return None
        result, _, reason = reply.partition(" ")
        self.last_reason = reason
        return result

    # {
    #   "責務": {"close": "子プロセスを終了する"},
    #   "副作用": {"_proc": "終了する"}
    # }
    def close(self) -> None:
        if self._proc.poll() is None and self._proc.stdin is not None:
            try:
                self._proc.stdin.write("quit\n")
                self._proc.stdin.flush()
            except OSError:
                pass
            self._proc.wait(timeout=5)
        for pipe in (self._proc.stdin, self._proc.stdout):
            if pipe is not None and not pipe.closed:
                pipe.close()

    def __enter__(self) -> "CoreProcessOracle":
        return self

    def __exit__(self, *exc: object) -> None:
        self.close()
