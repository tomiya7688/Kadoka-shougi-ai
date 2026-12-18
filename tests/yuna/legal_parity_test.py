"""python-shogi の合法手と Kadoka（kadoka::shogi）の合法手が一致することを乱歩局面で検証する（Issue #316）。"""

from __future__ import annotations

import os
import random
import subprocess
import unittest

import shogi

import support  # noqa: F401

GAMES = 40
MAX_PLIES = 160
SEED = 316


# {
#   "責務": {"random_walk_sfens": "python-shogi で乱歩し、各手番の SFEN と python-shogi の合法手を集める"},
#   "処理": ["startpos から各手番で一様ランダムに合法手を選ぶ", "各局面の sfen と USI の合法手集合を記録する", "終局したらその対局を終える"],
#   "引数": {"games": "対局数", "max_plies": "1 対局の最大手数", "seed": "乱数の種"},
#   "戻り値": {"positions": "(sfen, 合法手 USI の昇順リスト) の配列"}
# }
def random_walk_sfens(games, max_plies, seed):
    rng = random.Random(seed)
    positions = []
    for _ in range(games):
        board = shogi.Board()
        for _ply in range(max_plies):
            legal = sorted(move.usi() for move in board.legal_moves)
            positions.append((board.sfen(), legal))
            if not legal or board.is_game_over():
                break
            board.push(shogi.Move.from_usi(rng.choice(legal)))
    return positions


# {
#   "責務": {"kadoka_legal_moves": "Kadoka の kadoka_legal_dump で SFEN 群の合法手を得る"},
#   "処理": ["環境変数の実行ファイルを 1 回の起動で全 SFEN に適用する", "出力行を空白で分けて USI の集合にする"],
#   "引数": {"sfens": "SFEN の列"},
#   "戻り値": {"results": "各 SFEN の合法手 USI の昇順リスト。ERROR 行は文字列のまま返す"}
# }
def kadoka_legal_moves(sfens):
    binary = os.environ.get("KADOKA_LEGAL_DUMP", "")
    if not binary:
        raise RuntimeError("KADOKA_LEGAL_DUMP が未設定です（CMake の ENVIRONMENT で渡す）")
    completed = subprocess.run(
        [binary],
        input="\n".join(sfens) + "\n",
        capture_output=True,
        text=True,
        check=True,
        timeout=600,
    )
    lines = completed.stdout.split("\n")
    if len(lines) < len(sfens):
        raise RuntimeError("kadoka_legal_dump の出力行数が足りません")
    results = []
    for line in lines[: len(sfens)]:
        if line.startswith("ERROR"):
            results.append(line)
        else:
            results.append(sorted(line.split()) if line else [])
    return results


class LegalParityTest(unittest.TestCase):
    # {
    #   "責務": {"test_legal_moves_match_kadoka": "乱歩局面の全手番で python-shogi と Kadoka の合法手が完全一致することを確認する"},
    #   "処理": ["乱歩で局面を集める", "Kadoka の合法手を取る", "局面ごとに集合を比べ、差分を最大 5 件まで報告する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "補足": "局面数と手数は検証の規模の仮の値（Issue #316）。大きくすれば差分の検出力が上がる"
    # }
    def test_legal_moves_match_kadoka(self):
        positions = random_walk_sfens(GAMES, MAX_PLIES, SEED)
        self.assertGreater(len(positions), 1000)
        kadoka = kadoka_legal_moves([sfen for sfen, _ in positions])
        mismatches = []
        for (sfen, expected), actual in zip(positions, kadoka):
            if isinstance(actual, str):
                mismatches.append((sfen, expected, actual))
            elif sorted(expected) != actual:
                only_py = sorted(set(expected) - set(actual))
                only_kadoka = sorted(set(actual) - set(expected))
                mismatches.append((sfen, only_py, only_kadoka))
            if len(mismatches) >= 5:
                break
        self.assertEqual(mismatches, [], f"合法手の不一致（{len(positions)} 局面中）: {mismatches}")

    # {
    #   "責務": {"test_dump_rejects_bad_sfen": "壊れた SFEN が ERROR として返り、後続の行を壊さないことを確認する"},
    #   "処理": ["不正な SFEN と正しい SFEN を並べて渡す", "1 行目が ERROR、2 行目が正しい合法手になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "補足": "startpos の合法手は 30 手（Issue #316 の検証用の固定値）"
    # }
    def test_dump_rejects_bad_sfen(self):
        start = shogi.Board().sfen()
        results = kadoka_legal_moves(["this is not sfen", start])
        self.assertTrue(results[0].startswith("ERROR"))
        self.assertEqual(len(results[1]), 30)


if __name__ == "__main__":
    unittest.main()
