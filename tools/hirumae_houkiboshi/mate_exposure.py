"""対局記録から、a の手のあとに相手の 1 手詰めが残っていた回数を数える（#308 の 5.12 の切り分け用）。"""

import argparse
import json
from collections import Counter

import shogi

# {
#   責務: [mate_in_one_after: 手番側が指した後、相手に 1 手詰めの手があるかを調べる],
#   処理: [1: 局面に相手の合法手を順に指す] [2: 指した後に詰みなら真を返す],
#   引数: [board: 相手が手番の局面（変更しない）],
#   戻り値: [bool: 相手に 1 手詰めがあるか],
#   副作用: [なし],
#   エラー: [なし]
# }
def mate_in_one_for_side_to_move(board):
    """相手が手番の局面で、1 手で詰ませる手があるかを返す。"""
    for move in list(board.legal_moves):
        board.push(move)
        mated = board.is_checkmate()
        board.pop()
        if mated:
            return True
    return False


# {
#   責務: [analyze_game: 1 局の中で、a の各手のあとに相手の 1 手詰めが残っていたかを数える],
#   処理: [1: 手順を順に指す] [2: a の手ごとに、指した後の局面で相手の 1 手詰めを調べる] [3: 最後の a の手のあとに詰みがあったかを記録する],
#   引数: [game: 対局記録（moves と a_is_black を持つ）],
#   戻り値: [dict: a の手の数・1 手詰めを残した手の数・終局の理由]
#   副作用: [なし],
#   エラー: [不正な指し手があれば shogi が例外を送出する]
# }
def analyze_game(game):
    """1 局の a の手の詰みの残り方を数える。"""
    board = shogi.Board()
    a_moves = 0
    exposed = 0
    last_a_exposed = False
    for index, usi in enumerate(game["moves"]):
        mover_is_black = index % 2 == 0
        is_a = mover_is_black == game["a_is_black"]
        board.push_usi(usi)
        if is_a:
            a_moves += 1
            # 自分の手のあと、相手が手番になった局面で 1 手詰めを探す。
            flag = mate_in_one_for_side_to_move(board)
            exposed += int(flag)
            last_a_exposed = flag
    return {"a_moves": a_moves, "exposed": exposed, "last_a_exposed": last_a_exposed}


# {
#   責務: [main: 対局記録の JSON Lines を読み、a の 1 手詰めの残り方を集計して表示する],
#   処理: [1: 記録を読む] [2: 局ごとに analyze_game を呼ぶ] [3: 合計と、a が負けた局で最後の手に 1 手詰めが残っていた数を出す],
#   引数: [games: 対局記録の JSON Lines のパス]
#   戻り値: [0]
#   副作用: [標準出力に集計の JSON を書く]
#   エラー: [ファイルが読めない時は例外を送出する]
# }
def main():
    parser = argparse.ArgumentParser(description="a の手のあとの相手の 1 手詰めを数える")
    parser.add_argument("games", help="games.jsonl のパス")
    args = parser.parse_args()
    totals = Counter()
    lost_with_last_exposed = 0
    lost = 0
    with open(args.games, encoding="utf-8") as handle:
        for line in handle:
            game = json.loads(line)
            result = analyze_game(game)
            totals["a_moves"] += result["a_moves"]
            totals["exposed"] += result["exposed"]
            totals["games"] += 1
            if game["result"] == "b_win":
                lost += 1
                lost_with_last_exposed += int(result["last_a_exposed"])
    summary = {
        "games": totals["games"],
        "a_moves": totals["a_moves"],
        "a_moves_with_mate_in_one_for_opponent": totals["exposed"],
        "rate_per_a_move": round(totals["exposed"] / max(totals["a_moves"], 1), 4),
        "a_lost_games": lost,
        "a_lost_with_mate_in_one_after_last_a_move": lost_with_last_exposed,
    }
    print(json.dumps(summary, ensure_ascii=False, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
