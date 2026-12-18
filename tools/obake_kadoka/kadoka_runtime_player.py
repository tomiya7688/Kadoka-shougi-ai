#!/usr/bin/env python3
"""かどかを、Runtime の外部プロセス Player 契約（PersistentProcessAIBackend の行プロトコル）で動かす。

Runtime（C++）は局面を SFEN で渡し、手を Core が検査する。IllegalMove のとき Runtime は同じ局面で同じ Player を呼び直すため、
ここでは「直前に出した提案があり、同じ局面がもう一度来た」ことを拒否（IllegalMove）と読み、KadokaPlayer.report(False) して別の手を出す。
局面が進んでいれば、直前の提案は受理されたと読む（report(True)）。盤面は Core だけが変える。
"""

from __future__ import annotations

import argparse
import sys

from kadoka_core import KadokaConfig, KadokaPlayer
from kadoka_sfen import candidate_to_usi, parse_sfen

# 行プロトコルで使うマス名の段の文字から数への対応（a が 1 段目）。
RANK_NUMBER = {letter: index + 1 for index, letter in enumerate("abcdefghi")}


# {
#   "責務": {"usi_to_frame": "USI の手を、Runtime の行プロトコルの move 行にする"},
#   "処理": ["打ちなら drop 行にする", "通常手なら normal 行（筋・段・成り）にする"],
#   "引数": {"usi": "7g7f / 2c2b+ / P*5e の形の手"},
#   "戻り値": {"line": "move normal 7 7 7 6 0 の形の行"}
# }
def usi_to_frame(usi: str) -> str:
    if "*" in usi:
        piece, target = usi.split("*")
        return f"move drop {piece} {target[0]} {RANK_NUMBER[target[1]]}"
    promote = 1 if usi.endswith("+") else 0
    return f"move normal {usi[0]} {RANK_NUMBER[usi[1]]} {usi[2]} {RANK_NUMBER[usi[3]]} {promote}"


# {
#   "責務": {"RuntimeSession": "Runtime の要求を、同一手番の刺し直しを含めて KadokaPlayer へ橋渡しする"},
#   "処理": ["同じ局面の再要求を拒否と読む", "進んだ局面を受理と読む", "手数が戻ったら新規対局として記憶を空にする"],
#   "フィールド": {"player": "KadokaPlayer", "_last_sfen": "直前の局面", "_pending": "判定待ちの提案があるか", "_games": "対局の通し番号"},
#   "副作用": {"player": "提案・報告で記憶と trace が変わる"},
#   "補足": "提案を出せなくなったら resign の action を返す（Runtime の提出回数の上限より先に Kadoka の候補が尽きた場合）"
# }
class RuntimeSession:
    # {
    #   "責務": {"__init__": "設定から Player を作る"},
    #   "引数": {"config": "KadokaConfig"}
    # }
    def __init__(self, config: KadokaConfig) -> None:
        self.player = KadokaPlayer(config)
        self._last_sfen: str | None = None
        self._last_ply = 0
        self._pending = False
        self._games = 0

    # {
    #   "責務": {"decide": "局面を受けて、かどかの 1 提案を行プロトコルの行の一覧で返す"},
    #   "処理": ["直前の提案の受理・拒否を報告する", "新規対局なら記憶を空にして始める", "新しい局面なら手番を始める", "提案を出す。無ければ resign を返す"],
    #   "引数": {"sfen": "Runtime が渡した局面の SFEN"},
    #   "戻り値": {"lines": "move 行（または action 行）と info 行の一覧"},
    #   "副作用": {"player": "状態が変わる"}
    # }
    def decide(self, sfen: str) -> list[str]:
        ply = int(sfen.split()[-1])
        repeated = sfen == self._last_sfen
        if self._pending:
            self.player.report(not repeated)
            self._pending = False
        if self._last_sfen is None or (not repeated and ply <= self._last_ply):
            self._games += 1
            self.player.new_game(f"runtime-{self._games}")
        if not repeated:
            parsed = parse_sfen(sfen)
            self.player.begin_turn({"board": parsed["board"], "hand": parsed["hand"]}, ply)
        self._last_sfen, self._last_ply = sfen, ply
        action = self.player.propose()
        if action is None:
            return ["action resign", f"info kadoka_stop={self.player.trace[-1]['stop_reason']}"]
        entry = self.player.trace[-1]
        usi = candidate_to_usi(entry["candidate"], parse_sfen(sfen)["side"])
        self._pending = True
        return [usi_to_frame(usi), f"info kadoka_attempt={entry['attempt']} reasons={','.join(entry['reasons'])}"]


# {
#   "責務": {"serve": "標準入力の要求を読み、標準出力へ応答するループを回す"},
#   "処理": ["request 行から end 行までを 1 要求として読む", "相互持将棋の申し出は decline と答える", "それ以外は sfen を RuntimeSession.decide に渡す"],
#   "引数": {"session": "RuntimeSession", "stdin": "入力", "stdout": "出力"},
#   "副作用": {"stdout": "応答を書き出す"}
# }
def serve(session: RuntimeSession, stdin, stdout) -> None:
    for raw in stdin:
        line = raw.rstrip("\r\n")
        if not line.startswith("request "):
            continue
        request_id = line.split()[1]
        sfen, offer = "", False
        for raw_body in stdin:
            body = raw_body.rstrip("\r\n")
            if body == "end":
                break
            if body.startswith("sfen "):
                sfen = body[5:]
            elif body.startswith("interaction mutual_impasse_offer"):
                offer = True
        stdout.write(f"result {request_id}\n")
        if offer:
            stdout.write("agreement decline\n")
        else:
            for out in session.decide(sfen):
                stdout.write(out + "\n")
        stdout.write("end\n")
        stdout.flush()


# {
#   "責務": {"main": "引数から設定を作り、行プロトコルの Player として動く"},
#   "引数": {"argv": "コマンドライン引数（Runtime が --kadoka-session を足す）"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="おばけ かどか（Runtime 外部プロセス Player）")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--retry-limit", type=int, default=None)
    parser.add_argument("--presentation", action="store_true", help="表示を有効にする（着手は変わらない）")
    args, _ = parser.parse_known_args(argv)
    extra = {} if args.retry_limit is None else {"retry_limit": args.retry_limit}
    serve(RuntimeSession(KadokaConfig(seed=args.seed, presentation_enabled=args.presentation, **extra)), sys.stdin, sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
