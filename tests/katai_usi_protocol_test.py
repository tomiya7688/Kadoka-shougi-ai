#!/usr/bin/env python3
"""kadoka_usi_engine --ai katai を USI で対局させ、合法手だけで進むことと決定性を検査する。

使い方: python3 tests/katai_usi_protocol_test.py <kadoka_usi_engine のパス>
"""

from __future__ import annotations

import subprocess
import sys

# 対局を進める手数。終局まで指す試験は katai_full_game_test が受け持つ。
PLIES = 30
# 1回の起動を待つ秒数。
TIMEOUT_S = 120.0


# {
#   責務: [run_engine: USI コマンドを順に送り、標準出力の行と標準エラーを得る]
#   引数: [engine: 実行ファイル], [commands: 送るコマンド]
#   戻り値: [(lines, errors): 出力の行と標準エラー]
#   エラー: [終了コードが 0 以外なら RuntimeError、時間超過は TimeoutExpired]
# }
def run_engine(engine: str, commands: list[str]) -> tuple[list[str], str]:
    result = subprocess.run(
        [engine, "--ai", "katai"],
        input="".join(command + "\n" for command in commands),
        capture_output=True,
        encoding="utf-8",
        timeout=TIMEOUT_S,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(f"終了コード {result.returncode}: {result.stderr}")
    return result.stdout.splitlines(), result.stderr


# {
#   責務: [play: 平手から PLIES 手まで bestmove をつないで対局する]
#   引数: [engine: 実行ファイル]
#   戻り値: [moves: 指した手の列]
#   エラー: [不正な手は engine の標準エラーで検出し RuntimeError]
# }
def play(engine: str) -> list[str]:
    moves: list[str] = []
    for _ in range(PLIES):
        position = "position startpos" + (" moves " + " ".join(moves) if moves else "")
        lines, errors = run_engine(engine, ["usi", "isready", position, "go byoyomi 60000", "quit"])
        if errors:
            raise RuntimeError(f"標準エラー: {errors}")
        if "id name かたいやつ" not in lines:
            raise RuntimeError(f"名前が違う: {lines}")
        best = [line.split()[1] for line in lines if line.startswith("bestmove ")]
        if len(best) != 1:
            raise RuntimeError(f"bestmove が1件でない: {lines}")
        if best[0] == "resign":
            break
        moves.append(best[0])
    return moves


# {
#   責務: [main: 2回の対局が同じ手順になることを検査する]
#   引数: [argv: 実行ファイルのパス]
#   戻り値: [exit_code: 成功 0、失敗 1]
# }
def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("kadoka_usi_engine のパスを指定してください", file=sys.stderr)
        return 1
    try:
        first = play(argv[1])
        # 最後の局面まで position が受理されたことを確かめる。
        _, errors = run_engine(argv[1], ["position startpos moves " + " ".join(first), "quit"])
        if errors or first != play(argv[1]) or not first:
            raise RuntimeError(f"不正な手順または非決定的: {errors}")
        # 時間が無くても合法手を返す。
        lines, _ = run_engine(argv[1], ["position startpos", "go movetime 1", "quit"])
        if not any(line.startswith("bestmove ") and "resign" not in line for line in lines):
            raise RuntimeError(f"短い持ち時間で手が返らない: {lines}")
    except (RuntimeError, subprocess.TimeoutExpired) as error:
        print(f"katai_usi_protocol_test failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
