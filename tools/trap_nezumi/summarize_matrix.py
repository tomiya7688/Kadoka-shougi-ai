#!/usr/bin/env python3
# {
#   "責務": {"summarize_matrix.py": "usi_match の出力（games.jsonl と標準エラーの trap_decision 行）から、トラップネズミの対局マトリクスの集計表を作る（#307）"},
#   "処理": [
#     "各対局のディレクトリの games.jsonl を読み、トラップネズミ（a 側）の得点を数える",
#     "a 側の標準エラー engine_stderr_g<番号>_a.log から trap_decision 行を読み、搾取を使った局を数える",
#     "搾取を使った局のうち、トラップネズミが負けた割合（trap failure rate）を求める",
#     "ON と OFF の対応（同じ相手・同じ開始局面）から、得点差（exploit gain）と差の95%区間（正規近似）を求める"
#   ],
#   "引数": {
#     "--match": "名前=ディレクトリ の組（複数指定可）。例: off_vs_d2=/path/out_off_vs_d2",
#     "--pair": "ON と OFF の名前の組（ON:OFF の形）。複数指定可。得点差を出す"
#   },
#   "戻り値": {"exit_code": "0: 集計できた、1: 読めない・形式が違う"},
#   "エラー": {"FileNotFound": "games.jsonl が無い", "ValueError": "対局の結果の形式が想定と違う"},
#   "補足": [
#     "標準ライブラリのみを使う",
#     "trap failure の定義: 搾取（exploit=1）の判定を1回以上使った局のうち、トラップネズミが負けた局の割合（#307 の仮の定義）",
#     "得点は 勝ち 1、引き分け 0.5、負け 0。差の区間は2群の分散の和からの正規近似で、小標本では粗い"
#   ]
# }

import argparse
import json
import math
import os
import re
import sys

# 95% の標準正規分布の z 値
Z_95 = 1.959963984540054
# 標準エラーの判定行の形式
DECISION_PATTERN = re.compile(r"trap_decision reason=(\S+) exploit=([01])")


# {
#   "責務": {"load_games": "games.jsonl を読み、対局ごとの得点と搾取の使用を返す"},
#   "処理": ["対局行を1行ずつ読む", "a 側の結果を得点にする", "標準エラーから搾取の判定行を数える"],
#   "引数": {"match_dir": "対局の出力ディレクトリ"},
#   "戻り値": {"games": "対局ごとの辞書の列（score, exploit_moves, reason）"},
#   "副作用": "読み取りのみ",
#   "エラー": {"FileNotFound": "games.jsonl が無い", "ValueError": "結果が想定外"}
# }
def load_games(match_dir):
    path = os.path.join(match_dir, "games.jsonl")
    games = []
    with open(path, encoding="utf-8") as fp:
        for line in fp:
            line = line.strip()
            if not line:
                continue
            rec = json.loads(line)
            result = rec["result"]
            if result == "a_win":
                score = 1.0
            elif result == "b_win":
                score = 0.0
            elif result == "draw":
                score = 0.5
            else:
                raise ValueError(f"想定外の結果: {result}")
            log = os.path.join(match_dir, f"engine_stderr_g{rec['game']}_a.log")
            exploit_moves = 0
            if os.path.exists(log):
                with open(log, encoding="utf-8", errors="replace") as lf:
                    for text in lf:
                        found = DECISION_PATTERN.search(text)
                        if found and found.group(2) == "1":
                            exploit_moves += 1
            games.append({"game": rec["game"], "score": score, "exploit_moves": exploit_moves, "reason": rec["reason"]})
    return games


# {
#   "責務": {"mean_and_variance": "得点の平均と標本分散を返す"},
#   "処理": ["平均を求める", "標本分散（n-1）を求める。1件以下なら0"],
#   "引数": {"values": "得点の列"},
#   "戻り値": {"mean": "平均", "variance": "標本分散"},
#   "副作用": "なし",
#   "エラー": "なし"
# }
def mean_and_variance(values):
    n = len(values)
    if n == 0:
        return 0.0, 0.0
    mean = sum(values) / n
    if n == 1:
        return mean, 0.0
    variance = sum((v - mean) ** 2 for v in values) / (n - 1)
    return mean, variance


# {
#   "責務": {"summarize_one": "1つの対局マトリクスの集計行を作る"},
#   "処理": ["得点の平均と分散を求める", "搾取を使った局を数える", "搾取を使った局のうち負けた割合を求める"],
#   "引数": {"games": "対局ごとの辞書の列"},
#   "戻り値": {"row": "集計の辞書"},
#   "副作用": "なし",
#   "エラー": "なし"
# }
def summarize_one(games):
    scores = [g["score"] for g in games]
    mean, variance = mean_and_variance(scores)
    exploited = [g for g in games if g["exploit_moves"] > 0]
    losses = [g for g in exploited if g["score"] == 0.0]
    return {
        "games": len(games),
        "score": mean,
        "variance": variance,
        "exploit_games": len(exploited),
        "exploit_moves": sum(g["exploit_moves"] for g in games),
        "trap_failure_rate": (len(losses) / len(exploited)) if exploited else None,
    }


# {
#   "責務": {"pair_gain": "ON と OFF の得点差（exploit gain）と差の95%区間を求める"},
#   "処理": ["両群の平均と分散を求める", "差と標準誤差を求める", "差の95%区間を正規近似で求める"],
#   "引数": {"on": "ON 群の対局", "off": "OFF 群の対局"},
#   "戻り値": {"gain": "差", "low": "下限", "high": "上限"},
#   "副作用": "なし",
#   "エラー": "なし"
# }
def pair_gain(on, off):
    mean_on, var_on = mean_and_variance([g["score"] for g in on])
    mean_off, var_off = mean_and_variance([g["score"] for g in off])
    se = math.sqrt(var_on / max(len(on), 1) + var_off / max(len(off), 1))
    gain = mean_on - mean_off
    return {"gain": gain, "low": gain - Z_95 * se, "high": gain + Z_95 * se}


# {
#   "責務": {"main": "引数の対局ディレクトリを集計し、表と得点差を標準出力へ出す"},
#   "処理": ["--match を読み、各ディレクトリを集計する", "--pair の組で得点差を求める", "表を出す"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"exit_code": "0: 成功、1: 失敗"},
#   "副作用": "標準出力へ表を書く",
#   "エラー": {"FileNotFound": "ファイルが無い（終了コード1）", "ValueError": "形式が不正（終了コード1）"}
# }
def main(argv):
    parser = argparse.ArgumentParser(description="トラップネズミの対局マトリクスを集計する")
    parser.add_argument("--match", action="append", default=[], help="名前=ディレクトリ")
    parser.add_argument("--pair", action="append", default=[], help="ON名:OFF名")
    args = parser.parse_args(argv)
    try:
        table = {}
        for item in args.match:
            name, _, directory = item.partition("=")
            table[name] = load_games(directory)
            row = summarize_one(table[name])
            print(
                f"{name}: 局数={row['games']} 得点={row['score']:.3f} 分散={row['variance']:.3f} "
                f"搾取を使った局={row['exploit_games']} 搾取の判定数={row['exploit_moves']} "
                f"trap失敗率={'-' if row['trap_failure_rate'] is None else format(row['trap_failure_rate'], '.3f')}"
            )
        for item in args.pair:
            on_name, _, off_name = item.partition(":")
            result = pair_gain(table[on_name], table[off_name])
            print(
                f"exploit gain {on_name} - {off_name}: {result['gain']:+.3f} "
                f"95%区間=[{result['low']:+.3f}, {result['high']:+.3f}]"
            )
    except (OSError, KeyError, ValueError) as error:
        print(f"集計できません: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
