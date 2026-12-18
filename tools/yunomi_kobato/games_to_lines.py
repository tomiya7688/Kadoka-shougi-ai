#!/usr/bin/env python3
"""usi_match の games.jsonl を、kadoka_yunomi_sample_builder の入力行に変換する（#58）。

1 局を「先手視点の結果 平手からの指し手...」の 1 行にする。moves は開始局面の手（opening_moves）を
含む平手からの全手なので、そのまま使う。引き分けは 0 にする。
標準ライブラリだけで動く。
"""

import json
import sys

# {
#   "責務": {"black_result": "1 局の結果を先手視点の値（1・-1・0）にする"},
#   "処理": ["draw なら 0", "勝ち側の名前（a か b）が先手なら 1、後手なら -1"],
#   "引数": {"record": "games.jsonl の 1 局分の辞書"},
#   "戻り値": {"value": "先手視点の結果"},
#   "エラー": {"ValueError": "結果の表記が想定外の場合"}
# }
def black_result(record):
    result = record["result"]
    if result == "draw":
        return 0
    if result not in ("a_win", "b_win"):
        raise ValueError(f"想定外の結果です: {result}")
    winner = result[0]
    black_is_a = bool(record["a_is_black"])
    black_side = "a" if black_is_a else "b"
    return 1 if winner == black_side else -1


# {
#   "責務": {"convert": "games.jsonl を読み、builder の入力行を書く"},
#   "処理": ["1 行ずつ JSON として読む", "開始局面の手と対局中の手をつなぐ", "先手視点の結果を付けて 1 行にする"],
#   "引数": {"src": "games.jsonl のパス", "dst": "書き出す行のパス"},
#   "戻り値": {"count": "書いた局の数"},
#   "副作用": {"dst": "ファイルを作り直す"}
# }
def convert(src, dst):
    count = 0
    with open(src, encoding="utf-8") as fin, open(dst, "w", encoding="utf-8") as fout:
        for line in fin:
            line = line.strip()
            if not line:
                continue
            record = json.loads(line)
            # moves には開始局面の手も含まれるため、opening_moves は付け足さない
            moves = list(record["moves"])
            fout.write(" ".join([str(black_result(record))] + moves) + "\n")
            count += 1
    return count


def main(argv):
    if len(argv) != 3:
        print("usage: games_to_lines.py games.jsonl out.txt", file=sys.stderr)
        return 1
    print(f"converted games: {convert(argv[1], argv[2])}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
