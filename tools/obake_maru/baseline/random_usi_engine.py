#!/usr/bin/env python3
"""おばけ まるの比較用の基準 AI（合法手からの一様ランダム）。

まるの性能を測るための対照であり、公式 AI ではない。合法手は Core 判定器だけから得る（Issue #203 の基準）。
seed と手数から毎手の乱数を作るため、同じ seed・同じ対局なら同じ手順になる。
"""

from __future__ import annotations

import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from core_bridge import STARTPOS_SFEN, CoreJudge, position_sfen_from_tokens  # noqa: E402
from usi_engine import parse_setoption  # noqa: E402

# 表示名。公式の名前（おばけ まる）とは別の対照の名前にする。
BASELINE_NAME = "random-baseline"
DEFAULT_SEED = "random-baseline-seed"


# {
#   "責務": {"RandomUsiEngine": "USI の命令を受け、合法手から seed 付きの乱数で1手を選ぶ"},
#   "フィールド": {
#     "core": "Core 判定器（合法手の列挙に使う）",
#     "out": "応答の 1 行を書く関数",
#     "sfen": "現在の局面の SFEN",
#     "seed": "乱数の seed"
#   },
#   "副作用": {"out": "標準出力へ応答を書く"}
# }
class RandomUsiEngine:
    # {
    #   "責務": {"__init__": "判定器と出力関数を受け取り、平手の局面で始める"},
    #   "処理": ["判定器と出力関数を保存する", "平手の SFEN と既定の seed を入れる"],
    #   "引数": {"core": "Core 判定器", "out": "応答の出力関数"}
    # }
    def __init__(self, core: CoreJudge, out) -> None:
        self.core = core
        self.out = out
        self.sfen = STARTPOS_SFEN
        self.seed = DEFAULT_SEED

    # {
    #   "責務": {"handle": "USI の1行を処理し、続けるかを返す"},
    #   "処理": ["先頭の命令語で分岐する"],
    #   "引数": {"line": "標準入力の1行"},
    #   "戻り値": {"running": "quit 以外なら True"}
    # }
    def handle(self, line: str) -> bool:
        tokens = line.strip().split()
        if not tokens:
            return True
        command, args = tokens[0], tokens[1:]
        if command == "usi":
            self.out(f"id name {BASELINE_NAME}")
            self.out("id author Tomiya")
            self.out(f"option name Seed type string default {DEFAULT_SEED}")
            self.out("usiok")
        elif command == "isready":
            self.out("readyok")
        elif command == "setoption":
            name, value = parse_setoption(args)
            if name == "Seed" and value:
                self.seed = value
        elif command == "position":
            try:
                self.sfen = position_sfen_from_tokens(self.core, args)
            except ValueError as error:
                self.out(f"info string position error: {error}")
        elif command == "go":
            self.think()
        elif command == "quit":
            return False
        return True

    # {
    #   "責務": {"think": "合法手から seed 付きの乱数で1手を選び、bestmove を返す"},
    #   "処理": ["合法手を Core で列挙する", "合法手が無ければ resign", "seed と局面から乱数を作って1手選ぶ"],
    #   "副作用": {"out": "bestmove を書く"}
    # }
    def think(self) -> None:
        moves = self.core.legal_moves(self.sfen)
        if not moves:
            self.out("bestmove resign")
            return
        rng = random.Random(f"{self.seed}|{self.sfen}")
        self.out(f"bestmove {rng.choice(moves)}")


# {
#   "責務": {"main": "標準入力の USI 命令を読み、基準 AI として応答する"},
#   "処理": ["Core 判定器を起動する", "quit まで1行ずつ処理する", "終了時に判定器を閉じる"],
#   "戻り値": {"status": "正常終了なら 0"}
# }
def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    core = CoreJudge()

    def out(text: str) -> None:
        print(text, flush=True)

    engine = RandomUsiEngine(core, out)
    try:
        for line in sys.stdin:
            if not engine.handle(line):
                break
    finally:
        core.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
