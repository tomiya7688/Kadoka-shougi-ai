#!/usr/bin/env python3
"""対局数の累計から、学習サイクルを今起動すべきかを判定する CLI。学習そのものは起動しない。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

# 使える契機の方式。これ以外の policy はエラーにする（既定値は作らない）。
POLICIES = ("per_game", "every_n")
# 終了コード。
EXIT_TRIGGER = 0
EXIT_NO_TRIGGER = 1
EXIT_INPUT_ERROR = 2
# 状態ファイルに必要な項目名。
STATE_KEYS = ("finished_games_total", "last_trigger_total")


# {
#   "責務": {"TriggerError": "契機の判定に使う入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"TriggerError": "policy・N・累計の値が不正、または状態ファイルの読み込みに失敗したとき送出される"}
# }
class TriggerError(ValueError):
    pass


# {
#   "責務": {"check_count": "局数の値が 0 以上の整数か検査する"},
#   "処理": ["bool でない int か検査する", "0 以上か検査する"],
#   "引数": {"name": "エラー文に出す項目名", "value": "検査する値"},
#   "戻り値": {"value": "検査を通った整数"},
#   "エラー": {"TriggerError": "整数でない、bool、または負の値のとき"}
# }
def check_count(name: str, value: object) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise TriggerError(f"{name} は整数で指定してください: {value!r}")
    if value < 0:
        raise TriggerError(f"{name} は 0 以上で指定してください: {value}")
    return value


# {
#   "責務": {"check_every_n": "every_n の N が 1 以上の整数か検査する"},
#   "処理": ["None なら欠落としてエラーにする", "bool でない int か検査する", "1 以上か検査する"],
#   "引数": {"every_n": "利用者が指定した N（欠落なら None）"},
#   "戻り値": {"every_n": "検査を通った N"},
#   "エラー": {"TriggerError": "N が欠落、整数でない、bool、または 1 未満のとき"}
# }
def check_every_n(every_n: object) -> int:
    if every_n is None:
        raise TriggerError("policy が every_n のときは N（every_n）が必要です")
    if not isinstance(every_n, int) or isinstance(every_n, bool):
        raise TriggerError(f"N（every_n）は整数で指定してください: {every_n!r}")
    if every_n < 1:
        raise TriggerError(f"N（every_n）は 1 以上で指定してください: {every_n}")
    return every_n


# {
#   "責務": {"should_trigger": "累計局数と前回の起動時点から、今学習サイクルを起動すべきかを決める"},
#   "処理": ["policy が既知か検査する", "累計と前回値を 0 以上の整数として検査する", "累計が前回値以上か検査する", "per_game なら増えたかを見る", "every_n なら N の検査後、前回からの増分が N 以上かを見る"],
#   "引数": {"finished_games_total": "終了した対局の累計", "last_trigger_total": "前回起動したときの累計", "policy": "per_game または every_n", "every_n": "every_n のときの N（1以上の整数）。per_game では None のまま渡す"},
#   "戻り値": {"result": "trigger（bool）と reason（日本語の理由文）を持つ辞書"},
#   "副作用": {},
#   "エラー": {"TriggerError": "policy が未知、N が欠落・不正、累計が不正、または累計が前回値より小さいとき"}
# }
def should_trigger(
    finished_games_total: int,
    last_trigger_total: int,
    policy: str,
    every_n: int | None = None,
) -> dict:
    if policy not in POLICIES:
        raise TriggerError(f"未知の policy です: {policy}（使えるのは {', '.join(POLICIES)}）")
    finished = check_count("finished_games_total", finished_games_total)
    last = check_count("last_trigger_total", last_trigger_total)
    if finished < last:
        raise TriggerError(
            f"finished_games_total が last_trigger_total より小さいです: {finished} < {last}"
        )
    delta = finished - last
    if policy == "per_game":
        if delta > 0:
            return {
                "trigger": True,
                "reason": f"前回の起動から {delta} 局増えたため、1局ごとの契機で起動します",
            }
        return {
            "trigger": False,
            "reason": "前回の起動から局数が増えていないため、起動しません",
        }
    # policy は POLICIES のどれかなので、ここは every_n。
    n = check_every_n(every_n)
    if delta >= n:
        return {
            "trigger": True,
            "reason": f"前回の起動から {delta} 局たまり、N={n} 局に達したため起動します",
        }
    return {
        "trigger": False,
        "reason": f"前回の起動から {delta} 局で、N={n} 局に達していないため起動しません",
    }


# {
#   "責務": {"load_state": "状態ファイルを読み、累計と前回起動時点の整数を取り出す"},
#   "処理": ["ファイルを JSON として読む", "オブジェクトか検査する", "必要な項目が整数か検査する"],
#   "引数": {"path": "状態 JSON ファイルのパス"},
#   "戻り値": {"state": "finished_games_total と last_trigger_total を持つ辞書"},
#   "エラー": {"TriggerError": "読めない、JSON でない、オブジェクトでない、または項目が欠落・不正なとき"}
# }
def load_state(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            state = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise TriggerError(f"状態ファイルを読めません: {path} ({error})") from error
    if not isinstance(state, dict):
        raise TriggerError(f"状態ファイルがオブジェクトではありません: {path}")
    for key in STATE_KEYS:
        if key not in state:
            raise TriggerError(f"状態ファイルに {key} がありません: {path}")
        value = state[key]
        if not isinstance(value, int) or isinstance(value, bool):
            raise TriggerError(f"状態ファイルの {key} が整数ではありません: {path}")
    return {key: state[key] for key in STATE_KEYS}


# {
#   "責務": {"parse_args": "コマンドラインの引数を読む"},
#   "処理": ["--state・--policy・--every-n を定義する", "policy は POLICIES の中から選ばせる"],
#   "引数": {"argv": "コマンドラインの引数の配列"},
#   "戻り値": {"args": "読み取った引数の名前空間"},
#   "エラー": {"SystemExit": "必須引数の欠落や不明な policy のとき（argparse が終了コード 2 で終了する）"}
# }
def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="対局数の累計から学習サイクルを起動すべきか判定します。")
    parser.add_argument("--state", required=True, type=Path, help="累計を持つ状態 JSON ファイル")
    parser.add_argument("--policy", required=True, choices=POLICIES, help="契機の方式")
    parser.add_argument("--every-n", default=None, help="every_n のときの N（1以上の整数、必須）")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "状態ファイルと方式から契機を判定し、結果を JSON で出して終了コードを返す"},
#   "処理": ["引数を読む", "every_n の N を整数として読む（every_n 以外で指定されたらエラー）", "状態ファイルを読む", "should_trigger で判定する", "結果を JSON 1つで標準出力する"],
#   "引数": {"argv": "コマンドラインの引数の配列（省略時は sys.argv[1:]）"},
#   "戻り値": {"exit_code": "起動するなら 0、起動しないなら 1、入力エラーなら 2"},
#   "副作用": {"stdout": "判定結果の JSON を出す", "stderr": "入力エラーの理由を出す"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        every_n = None
        if args.every_n is not None:
            if args.policy != "every_n":
                raise TriggerError("--every-n は policy が every_n のときだけ指定できます")
            try:
                every_n = int(args.every_n)
            except ValueError as error:
                raise TriggerError(f"--every-n は整数で指定してください: {args.every_n}") from error
        state = load_state(args.state)
        result = should_trigger(
            state["finished_games_total"],
            state["last_trigger_total"],
            args.policy,
            every_n,
        )
    except TriggerError as error:
        print(str(error), file=sys.stderr)
        return EXIT_INPUT_ERROR
    print(json.dumps(result, ensure_ascii=False))
    return EXIT_TRIGGER if result["trigger"] else EXIT_NO_TRIGGER


if __name__ == "__main__":
    sys.exit(main())
