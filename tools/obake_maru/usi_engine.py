#!/usr/bin/env python3
"""おばけ まる（obake-maru）の USI エンジンの入口。

GUI・対局ランナーから USI の命令を受け、まるの決定（maru_decision）で指し手を返す。
合法性は Core 判定器（core_bridge.CoreJudge）だけが決める。発話は presentation 側にだけ置く（Issue #203）。
gameover（勝敗の通知。ShogiGUI 等の拡張）と、局面の進行から、発話のイベント（win・loss・own_piece_captured）を作る。
"""

from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Callable, Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))

from core_bridge import (  # noqa: E402
    STARTPOS_SFEN,
    CoreJudge,
    maru_move_to_usi,
    position_sfen_from_tokens,
    sfen_to_maru,
)
from maru_decision import MaruRetryState, decide  # noqa: E402
from maru_model import MaruConfig, Move, generate_candidates, move_key  # noqa: E402
from maru_presentation import MaruPresentation  # noqa: E402
from maru_records import decision_record, rejected_records  # noqa: E402

# 表示名。おばけ まるの名前を変えない（Issue #203）。
ENGINE_DISPLAY_NAME = "おばけ まる"
ENGINE_AUTHOR = "Tomiya"
# 既定の seed。setoption Seed で変えられる。
DEFAULT_SEED = "obake-maru-seed"
# 既定の予算（MaruConfig の仮値。#203）。
DEFAULT_BUDGET = MaruConfig().budget_steps


# {
#   "責務": {"parse_setoption": "USI の setoption 命令から、名前と値を取り出す"},
#   "処理": ["name と value の語で区切る", "値が無ければ空文字列にする"],
#   "引数": {"tokens": "setoption 命令の後ろの語の列"},
#   "戻り値": {"name": "オプション名", "value": "値（無ければ空文字列）"}
# }
def parse_setoption(tokens: list[str]) -> tuple[str, str]:
    text = " ".join(tokens)
    if not text.startswith("name "):
        return "", ""
    body = text[len("name ") :]
    if " value " in body:
        name, value = body.split(" value ", 1)
    else:
        name, value = body, ""
    return name.strip(), value.strip()


# {
#   "責務": {"ObakeMaruUsiEngine": "USI の命令を解釈し、まるの決定を USI の応答へ変える"},
#   "フィールド": {
#     "core": "Core 判定器（合法性の唯一の入口）",
#     "out": "USI の応答の 1 行を書く関数",
#     "sfen": "現在の局面の Core の SFEN",
#     "seed": "決定に使う seed",
#     "budget": "1 手の思考予算（step）",
#     "presentation": "発話の表示（ON/OFF は決定に影響しない）",
#     "trace_path": "由来つき記録（JSON 行）の出力先。None なら書かない",
#     "retry_state": "同一局面内で Core に拒否された候補",
#     "prev_own": "前回の go のときの自駒の枚数（駒取りの検出に使う）",
#     "prev_color": "前回の go のときの手番の側"
#   },
#   "副作用": {"trace_path": "記録の JSON 行を追記する", "out": "標準出力へ応答を書く"},
#   "補足": ["Core に if (maru) の分岐は入れない。まるだけの処理はこのエンジンに閉じる"]
# }
class ObakeMaruUsiEngine:
    # {
    #   "責務": {"__init__": "初期設定と既定の局面（平手）を持つ"},
    #   "処理": ["判定器と出力関数を受け取る", "既定の設定で状態を作る"],
    #   "引数": {"core": "Core 判定器", "out": "応答の出力関数"}
    # }
    def __init__(self, core: CoreJudge, out: Callable[[str], None]) -> None:
        self.core = core
        self.out = out
        self.sfen = STARTPOS_SFEN
        self.seed = DEFAULT_SEED
        self.budget = DEFAULT_BUDGET
        self.presentation = MaruPresentation(enabled=True)
        self.trace_path: Optional[Path] = None
        self.retry_state = MaruRetryState()
        self.prev_own: Optional[int] = None
        self.prev_color: Optional[str] = None

    # {
    #   "責務": {"handle": "USI の1行を処理し、続けるかを返す"},
    #   "処理": ["先頭の命令語で分岐する", "未知の命令は無視する（USI の慣例）"],
    #   "引数": {"line": "標準入力の1行"},
    #   "戻り値": {"running": "quit 以外なら True"}
    # }
    def handle(self, line: str) -> bool:
        tokens = line.strip().split()
        if not tokens:
            return True
        command, args = tokens[0], tokens[1:]
        if command == "usi":
            self.out(f"id name {ENGINE_DISPLAY_NAME}")
            self.out(f"id author {ENGINE_AUTHOR}")
            self.out(f"option name Seed type string default {DEFAULT_SEED}")
            self.out(f"option name Budget type spin default {DEFAULT_BUDGET} min 0 max 1000000")
            self.out("option name Presentation type check default true")
            self.out("option name TraceLog type string default -")
            self.out("usiok")
        elif command == "isready":
            self.out("readyok")
        elif command == "setoption":
            self.set_option(args)
        elif command == "usinewgame":
            self.new_game()
        elif command == "position":
            self.set_position(args)
        elif command == "go":
            self.think()
        elif command == "gameover":
            self.game_over(args[0] if args else "")
        elif command == "quit":
            return False
        return True

    # {
    #   "責務": {"set_option": "setoption 命令の Seed・Budget・Presentation・TraceLog を反映する"},
    #   "処理": ["名前と値を取り出す", "値を型に合わせて検査する", "未知の名前は無視する"],
    #   "引数": {"args": "setoption の後ろの語"},
    #   "副作用": {"seed": "Seed", "budget": "Budget", "presentation": "Presentation", "trace_path": "TraceLog"}
    # }
    def set_option(self, args: list[str]) -> None:
        name, value = parse_setoption(args)
        if name == "Seed" and value:
            self.seed = value
        elif name == "Budget" and value.isdigit():
            self.budget = int(value)
        elif name == "Presentation":
            self.presentation = MaruPresentation(enabled=value.lower() == "true")
        elif name == "TraceLog":
            self.trace_path = None if value in ("", "-") else Path(value)

    # {
    #   "責務": {"new_game": "新しい対局に入り、対局をまたぐ状態を消す"},
    #   "処理": ["拒否の記録と駒数の記録を空にする"],
    #   "副作用": {"retry_state": "新しい状態にする", "prev_own": "None にする", "prev_color": "None にする"}
    # }
    def new_game(self) -> None:
        self.retry_state = MaruRetryState()
        self.prev_own = None
        self.prev_color = None

    # {
    #   "責務": {"set_position": "position 命令の局面を Core で作り直す"},
    #   "処理": ["startpos で手が無ければ新しい対局として扱う", "手を Core で適用して SFEN を作る", "不正なら info string で知らせ、局面を変えない"],
    #   "引数": {"args": "position 命令の後ろの語"},
    #   "副作用": {"sfen": "局面を更新する"}
    # }
    def set_position(self, args: list[str]) -> None:
        try:
            sfen = position_sfen_from_tokens(self.core, args)
        except ValueError as error:
            self.out(f"info string position error: {error}")
            return
        if args[:1] == ["startpos"] and len(args) == 1:
            self.new_game()
        self.sfen = sfen

    # {
    #   "責務": {"emit_events": "発話のイベントを、設定が有効なときだけ info string として出す"},
    #   "処理": ["イベント符号ごとに文言を作る", "文言が無ければ何も出さない"],
    #   "引数": {"events": "イベント符号の列"},
    #   "副作用": {"out": "info string を書く"}
    # }
    def emit_events(self, events: list[str]) -> None:
        for event in events:
            text = self.presentation.utter_event(event)
            if text is not None:
                self.out(f"info string utterance {event} {text}")

    # {
    #   "責務": {"game_over": "gameover 命令の勝敗を、発話のイベントにする"},
    #   "処理": ["win なら win、lose なら loss、それ以外（draw など）は何もしない"],
    #   "引数": {"result": "gameover の後ろの語（win・lose・draw など）"},
    #   "副作用": {"out": "発話が有効なら info string を書く"}
    # }
    def game_over(self, result: str) -> None:
        if result == "win":
            self.emit_events(["win"])
        elif result == "lose":
            self.emit_events(["loss"])

    # {
    #   "責務": {"think": "現在の局面でまるの1手を決め、bestmove を返す"},
    #   "処理": [
    #     "自駒の枚数の減少から駒取りのイベントを作る",
    #     "maru_decision.decide で決める（判定は Core の合法性）",
    #     "採用された手を bestmove にする。採用が無ければ resign にする（#203 暫定の扱い）",
    #     "記録の出力先があれば決定と拒否の記録を追記する"
    #   ],
    #   "副作用": {"out": "info string と bestmove を書く", "trace_path": "記録を追記する", "retry_state": "拒否を記録する"},
    #   "補足": ["採用の無い場合の扱いは match/runtime 共通方針が未確定（Issue #203）。違法手だけでは負けにしない方針のため、ここでは暫定で resign を返す"]
    # }
    def think(self) -> None:
        position = sfen_to_maru(self.sfen)
        color = position.side_to_move
        own = sum(1 for (_piece, owner) in position.cells.values() if owner == color)
        if self.prev_color == color and self.prev_own is not None:
            lost = max(0, self.prev_own - own)
            self.emit_events(["own_piece_captured"] * lost)
        self.prev_own, self.prev_color = own, color

        sfen = self.sfen

        def judge(_position, move: Move) -> bool:
            return self.core.is_legal(sfen, maru_move_to_usi(move))

        try:
            result = decide(
                position,
                self.seed,
                judge,
                MaruConfig(budget_steps=self.budget),
                self.retry_state,
            )
        except ValueError as error:
            self.out(f"info string config error: {error}")
            self.out("bestmove resign")
            return

        usi_of = {move_key(m): maru_move_to_usi(m) for m in generate_candidates(position)}
        chosen = result["move"]
        move_usi = usi_of[chosen] if chosen is not None else None
        for trace in result["traces"]:
            if trace["move"] == chosen:
                text = self.presentation.utter_reason(trace["reason"])
                if text is not None:
                    self.out(f"info string utterance {trace['reason']} {text}")
        self.out(f"info string maru stop_reason {result['stop_reason']} status {result['decision_status']}")
        if self.trace_path is not None:
            self.write_records(result, sfen, move_usi, usi_of)
        if move_usi is None:
            # #203 暫定: 採用が無い時の扱いは共通方針が未確定のため、一時的に resign を返す。
            self.out("bestmove resign")
            return
        self.out(f"bestmove {move_usi}")

    # {
    #   "責務": {"write_records": "決定記録と拒否記録を JSON 行として追記する"},
    #   "処理": ["決定記録を1行書く", "拒否された提案を1行ずつ書く"],
    #   "引数": {
    #     "result": "decide の戻り値",
    #     "sfen": "決定の入力局面",
    #     "move_usi": "採用された手の USI（無ければ None）",
    #     "usi_of": "手の key から USI への辞書"
    #   },
    #   "副作用": {"trace_path": "JSON 行を追記する"}
    # }
    def write_records(self, result: dict, sfen: str, move_usi: Optional[str], usi_of: dict) -> None:
        assert self.trace_path is not None
        lines = [decision_record(result, sfen, move_usi)]
        lines += rejected_records(result, sfen, lambda key: usi_of.get(key, ""))
        with self.trace_path.open("a", encoding="utf-8") as handle:
            for line in lines:
                handle.write(json.dumps(line, ensure_ascii=False, sort_keys=True) + "\n")


# {
#   "責務": {"main": "標準入力の USI 命令を読み、応答を標準出力へ書く"},
#   "処理": ["Core 判定器を起動する", "quit が来るまで1行ずつ処理する", "終了時に判定器を閉じる"],
#   "戻り値": {"status": "正常終了なら 0"}
# }
def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    core = CoreJudge()

    def out(text: str) -> None:
        print(text, flush=True)

    engine = ObakeMaruUsiEngine(core, out)
    try:
        for line in sys.stdin:
            if not engine.handle(line):
                break
    finally:
        core.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
