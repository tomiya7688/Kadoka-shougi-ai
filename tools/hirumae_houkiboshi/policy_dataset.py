"""学習による方針の選択（D-5）の学習データの選び方と、採否の判定を定める（#308）。

学習データは、対局記録のどの局を使うかを source で選ぶ。
  league: リーグ全体の対局を使う。
  self: 真昼のほうき星自身の手（a の手）の局だけを使う。
  random_split: 局単位で seed 固定の乱数に従い、学習と検証に分ける（全体を混ぜる）。
採否の判定は、学習済みの選択器を同じ計算量で auto の既定と比べる（JUDGEMENT を参照）。
"""

import hashlib
import json

SOURCES = ("league", "self", "random_split")

# {
#   責務: [JUDGEMENT: 学習による方針の選択を採る条件を、学習の前に固定する（D-5）],
#   処理: [1: 比較は同じ nodes の対局で行う] [2: 200 局以上で、得点率が 0.52 以上、かつ Wilson 95% 区間の下限が 0.5 を超えた時だけ採る],
#   フィールド: [min_games: 対局数の下限] [min_rate: 得点率の下限] [min_lower: 区間下限の下限],
#   副作用: [なし],
#   エラー: [なし]
# }
JUDGEMENT = {"min_games": 200, "min_rate": 0.52, "min_lower": 0.5}


# {
#   責務: [game_split: 局の番号を、seed 固定の乱数で学習と検証に分ける（局単位。同じ局の手を両方に入れない）],
#   処理: [1: 局番号の文字列を SHA-256 で数に直す] [2: seed と合わせた乱数の値で、検証へ入れる割合を決める],
#   引数: [game_id: 局の番号（文字列）] [seed: 乱数の種] [valid_fraction: 検証へ入れる割合]
#   戻り値: [split: "train" か "valid"],
#   副作用: [なし],
#   エラー: [valid_fraction が 0 から 1 の外なら ValueError]
# }
def game_split(game_id, seed, valid_fraction):
    """局番号から学習と検証の区分を決める。"""
    if not 0.0 <= valid_fraction <= 1.0:
        raise ValueError("valid_fraction は 0 から 1 の範囲である必要があります")
    digest = hashlib.sha256(f"{seed}|{game_id}".encode("utf-8")).digest()
    value = int.from_bytes(digest[:8], "big") / float(2**64)
    return "valid" if value < valid_fraction else "train"


# {
#   責務: [select_games: 対局記録を source の規則で選ぶ（学習に使う局の一覧を作る）],
#   処理: [1: source の名前を確かめる] [2: league は全局を返す] [3: self は a の手が含まれる局（a_is_black を持つ局）だけを返す] [4: random_split は局の区分で valid 以外を返す],
#   引数: [games: 対局記録の列（game と a_is_black と moves を持つ）] [source: league・self・random_split のいずれか] [seed: random_split の乱数の種] [valid_fraction: random_split の検証の割合] [split: random_split で使う区分（train か valid）],
#   戻り値: [list: 選んだ対局記録の列],
#   副作用: [なし],
#   エラー: [source が不正なら ValueError]
# }
def select_games(games, source, seed=308, valid_fraction=0.2, split="train"):
    """学習データの source に従って対局記録を選ぶ。"""
    if source not in SOURCES:
        raise ValueError(f"source が不正です: {source}")
    if source == "league":
        return list(games)
    if source == "self":
        return [game for game in games if "a_is_black" in game]
    return [game for game in games if game_split(str(game["game"]), seed, valid_fraction) == split]


# {
#   責務: [load_games: 対局記録の JSON Lines を読む],
#   処理: [1: ファイルを 1 行ずつ読む] [2: 空行を飛ばして JSON にする],
#   引数: [paths: games.jsonl のパスの列],
#   戻り値: [list: 対局記録の列],
#   副作用: [なし],
#   エラー: [ファイルが読めない・JSON が壊れている時は例外を送出する]
# }
def load_games(paths):
    """対局記録を読み込む。"""
    rows = []
    for path in paths:
        with open(path, encoding="utf-8") as handle:
            for line in handle:
                if line.strip():
                    rows.append(json.loads(line))
    return rows


# {
#   責務: [is_adopted: 学習による方針の選択を、JUDGEMENT の条件で採るかを判定する],
#   処理: [1: 対局数が下限未満なら採らない] [2: 得点率が下限未満なら採らない] [3: Wilson 95% 区間の下限が閾値以下なら採らない],
#   引数: [games: 対局数] [rate: 得点率] [lower: Wilson 95% 区間の下限],
#   戻り値: [bool: 採るなら真],
#   副作用: [なし],
#   エラー: [なし]
# }
def is_adopted(games, rate, lower):
    """判定条件に照らして採否を返す。"""
    if games < JUDGEMENT["min_games"]:
        return False
    if rate < JUDGEMENT["min_rate"]:
        return False
    return lower > JUDGEMENT["min_lower"]
