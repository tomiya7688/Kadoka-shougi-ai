#!/usr/bin/env python3
"""かどかの超軽量ベンチマーク。平均時間と、提案列の digest（再現性の確認用）を測る CLI。"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time

from kadoka_core import KadokaConfig, KadokaError, KadokaPlayer

# 1 手番ごとに拒否を入れる周期。仮の値（#216: 周期は実測後に決める）。
ILLEGAL_EVERY = 3
# 対局を作り直す手番数。仮の値（#216: 実測後に決める）。
TURNS_PER_GAME = 50


# {
#   "責務": {"starting_board": "平手の初期配置を、かどかの盤面の形（マス名から側と駒の種類）で返す"},
#   "処理": ["自分の駒（段 g・h・i）と相手の駒（段 a・b・c）を並べる"],
#   "戻り値": {"board": "マス名から {side, kind} への辞書"},
#   "副作用": {}
# }
def starting_board() -> dict:
    back_row = ["lance", "knight", "silver", "gold", "king", "gold", "silver", "knight", "lance"]
    board: dict = {}
    for index, kind in enumerate(back_row):
        file_no = index + 1
        board[f"{file_no}i"] = {"side": "self", "kind": kind}
        board[f"{10 - file_no}a"] = {"side": "enemy", "kind": kind}
    board["2h"] = {"side": "self", "kind": "rook"}
    board["8h"] = {"side": "self", "kind": "bishop"}
    board["8b"] = {"side": "enemy", "kind": "rook"}
    board["2b"] = {"side": "enemy", "kind": "bishop"}
    for file_no in range(1, 10):
        board[f"{file_no}g"] = {"side": "self", "kind": "pawn"}
        board[f"{file_no}c"] = {"side": "enemy", "kind": "pawn"}
    return board


# {
#   "責務": {"run_lightweight_benchmark": "固定の初期配置で提案と拒否の周期を回し、件数・時間・digest を返す"},
#   "処理": ["対局と設定を作る", "手番ごとに提案し、一定の周期で拒否して刺し直す", "提案列の digest を作る", "時間を測る"],
#   "引数": {"decisions": "手番の数（1 以上の整数）", "seed": "seed（整数）"},
#   "戻り値": {"result": "decisions・proposals・illegal_reports・none_results・seconds・seconds_per_decision・proposal_digest を持つ辞書"},
#   "副作用": {},
#   "補足": "時間は実行環境で変わるため、比較は件数と proposal_digest で行う。時間の上限は未設定（#216: 実測後に決める）",
#   "エラー": {"KadokaError": "decisions が 1 未満、または seed が不正なとき"}
# }
def run_lightweight_benchmark(decisions: int, seed: int) -> dict:
    if not isinstance(decisions, int) or isinstance(decisions, bool) or decisions < 1:
        raise KadokaError(f"decisions は 1 以上の整数で指定してください: {decisions!r}")
    config = KadokaConfig(seed=seed, distraction_enabled=True, distraction_rate=0.1)
    player = KadokaPlayer(config)
    board = starting_board()
    digest = hashlib.sha256()
    proposals = 0
    illegal_reports = 0
    none_results = 0
    player.new_game("benchmark-0")
    started = time.perf_counter()
    for turn in range(decisions):
        if turn > 0 and turn % TURNS_PER_GAME == 0:
            player.end_game("lose")
            player.new_game(f"benchmark-{turn // TURNS_PER_GAME}")
        player.begin_turn({"board": board}, turn % TURNS_PER_GAME)
        action = player.propose()
        if action is None:
            none_results += 1
            continue
        if turn % ILLEGAL_EVERY == 0:
            player.report(False)
            illegal_reports += 1
            digest.update(f"{action['from']}{action['to']}x|".encode("utf-8"))
            action = player.propose()
            if action is None:
                none_results += 1
                continue
        player.report(True)
        proposals += 1
        digest.update(f"{action['from']}{action['to']}|".encode("utf-8"))
    elapsed = time.perf_counter() - started
    return {
        "fixture": "starting_position",
        "seed": seed,
        "decisions": decisions,
        "proposals": proposals,
        "illegal_reports": illegal_reports,
        "none_results": none_results,
        "seconds": round(elapsed, 6),
        "seconds_per_decision": round(elapsed / decisions, 9),
        "proposal_digest": digest.hexdigest(),
    }


# {
#   "責務": {"main": "ベンチマークを引数で実行し、結果を JSON で標準出力に出す"},
#   "処理": ["引数を読む", "ベンチマークを実行する", "JSON を表示する"],
#   "引数": {"argv": "コマンドライン引数の一覧（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功 0、入力の誤り 2）"},
#   "副作用": {"標準出力": "結果の JSON を出す"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="おばけ かどか の超軽量ベンチマーク")
    parser.add_argument("--decisions", type=int, default=1000, help="手番の数（既定 1000）")
    parser.add_argument("--seed", type=int, default=1, help="seed（既定 1）")
    args = parser.parse_args(argv)
    try:
        result = run_lightweight_benchmark(args.decisions, args.seed)
    except KadokaError as error:
        print(f"入力の誤り: {error}", file=sys.stderr)
        return 2
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
