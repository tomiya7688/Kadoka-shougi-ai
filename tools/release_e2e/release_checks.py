#!/usr/bin/env python3
"""リリース前E2Eのうち、配布成果物の複数AI対局と対局履歴の整合性を確かめる（#104）。

仕様の正本は doc/release/RELEASE_E2E.md。標準ライブラリだけで動く。
使い方:
  release_checks.py match <stage-dir> <work-dir>
  release_checks.py history <history.jsonl>
終了コードは 0（成功）、1（不合格）、2（使い方の誤り）。
"""

import json
import os
import subprocess
import sys

# {
#   "責務": "MATCH_SETTINGS: 仮対戦の固定条件（#104）",
#   "補足": "値は仮で、品質基準が決まったら見直す（#104）。開始局面を乱数で作らないのは、Kadoka の USI エンジンが候補手を返さないため。"
# }
MATCH_SETTINGS = {"games": 2, "seed": 1, "go": {"nodes": 2000}, "max_plies": 80, "opening_plies": 0, "timeout_margin_ms": 30000}  # 仮の値 (#104)

# {
#   "責務": "PLAYERS: 仮対戦に参加する 2 つの AI（同じエンジンで評価項目が違う。#104）"
# }
PLAYERS = {"a": ("kadoka-material-king-safety", "material=1,king_safety=1"), "b": ("kadoka-material", "material=1")}  # 仮の値 (#104)

# 盤面を進めずに終わった対局の理由。どれか1つでもあれば release blocker とする。
FAILURE_REASONS = ("timeout", "crash", "none", "time_forfeit")
# エンジンが標準エラーに出す、指し手の不正と着手生成の失敗の文言
ENGINE_ERRORS = ("合法でない手", "着手の生成に失敗しました")
START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"


# {
#   "責務": "CheckFailed: 検査の不合格を表す"
# }
class CheckFailed(Exception):
    pass


# {
#   "責務": "require: 条件が偽なら検査を不合格にする",
#   "引数": {"condition": "成り立つべき条件", "message": "不合格の理由"},
#   "戻り値": "なし",
#   "エラー": {"CheckFailed": "条件が偽"}
# }
def require(condition, message):
    if not condition:
        raise CheckFailed(message)


# {
#   "責務": "replay: 評価項目の指定と対局の全指し手を、配布成果物のエンジンに読ませて確かめる",
#   "処理": ["setoption と position を送って quit する", "終了コード、評価項目の指定の誤り、不正な手の報告を調べる"],
#   "引数": {"engine": "エンジンの場所", "eval_terms": "評価項目の指定", "moves": "開始局面からの指し手"},
#   "戻り値": "なし",
#   "エラー": {"CheckFailed": "エンジンが異常終了、評価項目が無効、または指し手が不正"}
# }
def replay(engine, eval_terms, moves):
    position = "position startpos" + (" moves " + " ".join(moves) if moves else "")
    commands = f"usi\nsetoption name EvalTerms value {eval_terms}\nisready\n{position}\nquit\n"
    done = subprocess.run([engine], input=commands.encode("utf-8"), capture_output=True, timeout=60)
    out = done.stdout.decode("utf-8", errors="replace")
    err = done.stderr.decode("utf-8", errors="replace")
    require(done.returncode == 0, f"エンジンが終了コード {done.returncode} で終わりました")
    require("EvalTerms error" not in out, f"評価項目の指定が無効です: {eval_terms}")
    require(err == "", f"指し手を再生できません: {err.strip()}")


# {
#   "責務": "check_match: 2 つの AI の仮対戦を配布成果物のエンジンで実行し、結果を検査する（#104）",
#   "処理": ["設定を書いて対局ランナーを実行する", "局数・終了理由・手数・エンジンの標準エラーを調べる", "全対局の指し手を再生して合法性を確かめる"],
#   "引数": {"stage": "配布成果物の場所", "work": "出力先（この実行専用）"},
#   "戻り値": "なし",
#   "副作用": "work に設定・対局記録・集計・エンジンのログを書く",
#   "エラー": {"CheckFailed": "対局の実行失敗、または記録が条件を満たさない"}
# }
def check_match(stage, work):
    engine = os.path.abspath(os.path.join(stage, "bin", "kadoka_usi_engine"))
    require(os.path.isfile(engine), f"配布成果物にエンジンがありません: {engine}")
    engines = {
        side: {"name": name, "command": engine, "options": {"EvalTerms": terms}}
        for side, (name, terms) in PLAYERS.items()
    }
    os.makedirs(work, exist_ok=True)
    config_path = os.path.join(work, "config.json")
    with open(config_path, "w", encoding="utf-8") as f:
        json.dump({"engines": engines, "match": MATCH_SETTINGS}, f)
    runner = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "usi_match", "usi_match.py")
    out_dir = os.path.join(work, "result")
    done = subprocess.run([sys.executable, "-B", runner, "--config", config_path, "--out", out_dir], timeout=600)
    require(done.returncode == 0, f"対局ランナーが終了コード {done.returncode} で終わりました")

    with open(os.path.join(out_dir, "games.jsonl"), encoding="utf-8") as f:
        games = [json.loads(line) for line in f if line.strip()]
    require(len(games) == MATCH_SETTINGS["games"], f"局数が {len(games)} です")
    for game in games:
        label = f"対局 {game['game']}"
        require(game["reason"] not in FAILURE_REASONS, f"{label} が {game['reason']} で終わりました")
        require(0 < game["plies"] == len(game["moves"]), f"{label} の手数と指し手の記録が合いません")
    require({g["a_is_black"] for g in games} == {True, False}, "先後が入れ替わっていません")
    for name in os.listdir(out_dir):
        if name.startswith("engine_stderr_"):
            with open(os.path.join(out_dir, name), encoding="utf-8", errors="replace") as f:
                text = f.read()
            require(not any(e in text for e in ENGINE_ERRORS), f"{name} にエンジンの失敗があります")
    for game in games:
        replay(engine, PLAYERS["a"][1], game["moves"])
    replay(engine, PLAYERS["b"][1], [])
    print(f"multi-ai match: games={len(games)} reasons={[g['reason'] for g in games]}")


# {
#   "責務": "check_history: ユーザーモデル E2E が書いた対局履歴の game_id と ply の整合性を確かめる",
#   "処理": ["開始局面と終局局面の 2 行を読む", "schema・version・game_id・ply・手番を調べる"],
#   "引数": {"path": "history.jsonl の場所"},
#   "戻り値": "なし",
#   "エラー": {"CheckFailed": "整合しない", "OSError": "読めない", "ValueError": "JSON でない"},
#   "補足": "clock と終局結果の検査は、対局全体の履歴を出力する接続（#85）の後に足す。"
# }
def check_history(path):
    with open(path, encoding="utf-8") as f:
        records = [json.loads(line) for line in f if line.strip()]
    require(len(records) == 2, f"履歴が {len(records)} 行です（開始局面と終局局面の 2 行が必要）")
    for record in records:
        require(record.get("schema") == "kadoka.board_state" and record.get("version") == 1, "schema か version が違います")
        require(isinstance(record.get("ply"), int), "ply が整数ではありません")
        side = "black" if record["ply"] % 2 == 0 else "white"
        require(record.get("side_to_move") == side, f"ply {record['ply']} と手番が合いません")
        require(str(record.get("sfen", "")).split(" ")[1:2] == [side[0]], "sfen の手番が合いません")
    first, last = records
    require(bool(first.get("game_id")) and first.get("game_id") == last.get("game_id"), "game_id が一致しません")
    require(first["ply"] == 0 and first["sfen"] == START_SFEN, "先頭が ply 0 の開始局面ではありません")
    require(last["ply"] > 0, "終局局面の ply が 0 以下です")
    print(f"game history: game_id={first['game_id']} plies={last['ply']}")


# {
#   "責務": "main: サブコマンドを実行して終了コードを返す",
#   "引数": {"argv": "プログラム名を除く引数"},
#   "戻り値": "0 成功 / 1 不合格 / 2 使い方の誤り"
# }
def main(argv):
    try:
        if len(argv) == 3 and argv[0] == "match":
            check_match(argv[1], argv[2])
        elif len(argv) == 2 and argv[0] == "history":
            check_history(argv[1])
        else:
            print("usage: release_checks.py match <stage-dir> <work-dir> | history <history.jsonl>", file=sys.stderr)
            return 2
    except (CheckFailed, OSError, ValueError, KeyError, subprocess.TimeoutExpired) as error:
        print(f"release check failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main(sys.argv[1:]))
