#!/usr/bin/env python3
"""学習前後の対局 summary.json と games.jsonl から、更新を採用するか戻すかを判定する CLI。"""

from __future__ import annotations

import argparse
import json
import sys
from fractions import Fraction
from pathlib import Path

# 使える指標。これ以外の指標名はエラーにする（既定値は作らない）。
METRICS = ("win_rate", "time_forfeit_rate", "dangerous_move_rate")
# 指標ごとの向き。True なら低いほど良い。
LOWER_IS_BETTER = {"win_rate": False, "time_forfeit_rate": True, "dangerous_move_rate": True}
# 危険手率の指標名。判定ファイル（--danger-flags-before / --danger-flags-after）を必要とする。
DANGER_METRIC = "dangerous_move_rate"
# 終了コード。
EXIT_ADOPT = 0
EXIT_REJECT = 1
EXIT_UNDETERMINED = 2
GAMES_FILE_NAME = "games.jsonl"


# {
#   "責務": {"GateError": "判定に使う入力の不備や判定不能を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"GateError": "入力の読み込み・検査に失敗したとき、または判定できないとき送出される"}
# }
class GateError(Exception):
    pass


# {
#   "責務": {"parse_min_gain": "--min-gain の値を、誤差の無い有理数として読む"},
#   "処理": ["有限の数として読めるか検査する", "0 以上か検査する"],
#   "引数": {"text": "コマンドラインで渡された文字列"},
#   "戻り値": {"min_gain": "Fraction の改善量の下限"},
#   "エラー": {"ArgumentTypeError": "数として読めない、有限でない、または負の値のとき"}
# }
def parse_min_gain(text: str) -> Fraction:
    try:
        value = Fraction(text)
    except (ValueError, ZeroDivisionError) as error:
        raise argparse.ArgumentTypeError("--min-gain は数で指定してください") from error
    # Fraction は nan・inf を作れないため、ここでは負の値だけを検査する。
    if value < 0:
        raise argparse.ArgumentTypeError("--min-gain は 0 以上で指定してください")
    return value


# {
#   "責務": {"parse_min_games": "--min-games の値が 1 以上の整数か検査する"},
#   "処理": ["整数として読めるか検査する", "1 以上か検査する"],
#   "引数": {"text": "コマンドラインで渡された文字列"},
#   "戻り値": {"min_games": "1 以上の整数"},
#   "エラー": {"ArgumentTypeError": "整数でない、または 1 未満のとき"}
# }
def parse_min_games(text: str) -> int:
    try:
        value = int(text)
    except ValueError as error:
        raise argparse.ArgumentTypeError("--min-games は整数で指定してください") from error
    if value < 1:
        raise argparse.ArgumentTypeError("--min-games は 1 以上で指定してください")
    return value


# {
#   "責務": {"load_summary": "summary.json を読み、必要な項目を検査する"},
#   "処理": ["ファイルを JSON として読む", "オブジェクトか検査する", "games と a_win が整数か検査する"],
#   "引数": {"path": "summary.json のパス"},
#   "戻り値": {"summary": "読み込んだ辞書"},
#   "エラー": {"GateError": "読めない、JSON でない、または項目が不足・不正なとき"}
# }
def load_summary(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            summary = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise GateError(f"summary.json を読めません: {path} ({error})") from error
    if not isinstance(summary, dict):
        raise GateError(f"summary.json がオブジェクトではありません: {path}")
    for key in ("games", "a_win"):
        value = summary.get(key)
        if not isinstance(value, int) or isinstance(value, bool):
            raise GateError(f"summary.json の {key} が整数ではありません: {path}")
    return summary


# {
#   "責務": {"load_games": "同じフォルダの games.jsonl を読み、1局ずつの辞書にする"},
#   "処理": ["空行を飛ばして1行ずつ JSON として読む", "result と reason が文字列か検査する"],
#   "引数": {"folder": "summary.json があるフォルダ"},
#   "戻り値": {"games": "1局を表す辞書のリスト"},
#   "エラー": {"GateError": "ファイルが無い、JSON として読めない、または項目が不正なとき"}
# }
def load_games(folder: Path) -> list[dict]:
    path = folder / GAMES_FILE_NAME
    games = []
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
    except OSError as error:
        raise GateError(f"games.jsonl を読めません: {path} ({error})") from error
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            game = json.loads(line)
        except json.JSONDecodeError as error:
            raise GateError(f"games.jsonl の {number} 行目が JSON ではありません: {path}") from error
        if not isinstance(game, dict) or not isinstance(game.get("result"), str) or not isinstance(game.get("reason"), str):
            raise GateError(f"games.jsonl の {number} 行目に result・reason がありません: {path}")
        games.append(game)
    return games


# {
#   "責務": {"load_side": "学習前後の片方について、summary と games.jsonl から指標の元の数を作る"},
#   "処理": ["summary.json を読む", "同じフォルダの games.jsonl を読む", "局数と a の勝ち数、a の時間切れ負けを数える", "summary の局数・勝ち数と一致するか検査する"],
#   "引数": {"summary_path": "summary.json のパス"},
#   "戻り値": {"stats": "games・a_win・time_forfeit_loss を持つ辞書"},
#   "エラー": {"GateError": "読み込みに失敗したとき、または summary と games.jsonl が一致しないとき"}
# }
def load_side(summary_path: Path) -> dict:
    summary = load_summary(summary_path)
    games = load_games(summary_path.parent)
    stats = {
        "games": len(games),
        "a_win": sum(1 for g in games if g["result"] == "a_win"),
        # a が時間切れで負けた局は、結果が b_win で理由が time_forfeit のもの。
        "time_forfeit_loss": sum(
            1 for g in games if g["result"] == "b_win" and g["reason"] == "time_forfeit"
        ),
    }
    # summary.json と games.jsonl が食い違う場合は、どちらを信じるか決められないので判定しない。
    if summary["games"] != stats["games"] or summary["a_win"] != stats["a_win"]:
        raise GateError(
            f"summary.json と games.jsonl が一致しません: {summary_path} "
            f"(summary games={summary['games']} a_win={summary['a_win']}, "
            f"games.jsonl games={stats['games']} a_win={stats['a_win']})"
        )
    return stats


# {
#   "責務": {"load_danger_stats": "危険判定ファイルを読み、危険と判定された手数と手の総数を数える"},
#   "処理": ["判定ファイルを JSON として読む", "games が配列か検査する", "各局の game が整数で重複しないか検査する", "flags が真偽値の配列か検査する", "games.jsonl の局の集合と一致するか検査する", "各局の flags の長さが plies と一致するか検査する", "危険と判定された手の数と手の総数を集計する"],
#   "引数": {"folder": "summary.json があるフォルダ（games.jsonl を読む）", "flags_path": "危険判定ファイルのパス"},
#   "戻り値": {"stats": "danger_flagged（危険と判定された手の数）と danger_moves（手の総数）を持つ辞書"},
#   "エラー": {"GateError": "判定ファイルが無い、JSON でない、形式が不正、局の集合や手数が games.jsonl と一致しないとき"}
# }
def load_danger_stats(folder: Path, flags_path: Path) -> dict:
    try:
        with open(flags_path, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise GateError(f"危険判定ファイルを読めません: {flags_path} ({error})") from error
    if not isinstance(data, dict) or not isinstance(data.get("games"), list):
        raise GateError(f"危険判定ファイルに games の配列がありません: {flags_path}")
    flags_by_game: dict[int, list] = {}
    for entry in data["games"]:
        if not isinstance(entry, dict):
            raise GateError(f"危険判定ファイルの games に、オブジェクトでない要素があります: {flags_path}")
        game = entry.get("game")
        if not isinstance(game, int) or isinstance(game, bool):
            raise GateError(f"危険判定ファイルの game が整数ではありません: {flags_path}")
        if game in flags_by_game:
            raise GateError(f"危険判定ファイルの game 番号が重複しています: {game} ({flags_path})")
        flags = entry.get("flags")
        if not isinstance(flags, list) or not all(isinstance(v, bool) for v in flags):
            raise GateError(f"危険判定ファイルの game {game} の flags が真偽値の配列ではありません: {flags_path}")
        flags_by_game[game] = flags

    # games.jsonl の局ごとの手数と、局の番号を読む。
    plies_by_game: dict[int, int] = {}
    for game in load_games(folder):
        number = game.get("game")
        plies = game.get("plies")
        if not isinstance(number, int) or isinstance(number, bool):
            raise GateError(f"games.jsonl に整数の game がありません: {folder / GAMES_FILE_NAME}")
        if not isinstance(plies, int) or isinstance(plies, bool):
            raise GateError(f"games.jsonl の game {number} に整数の plies がありません: {folder / GAMES_FILE_NAME}")
        if number in plies_by_game:
            raise GateError(f"games.jsonl の game 番号が重複しています: {number} ({folder / GAMES_FILE_NAME})")
        plies_by_game[number] = plies

    # 判定ファイルと games.jsonl の局の集合が違うなら、どちらが正しいか決められないので判定しない。
    if set(flags_by_game) != set(plies_by_game):
        raise GateError(
            f"危険判定ファイルの局の集合が games.jsonl と一致しません: {flags_path} "
            f"(判定ファイル={sorted(flags_by_game)}, games.jsonl={sorted(plies_by_game)})"
        )
    flagged = 0
    moves = 0
    for number, flags in flags_by_game.items():
        if len(flags) != plies_by_game[number]:
            raise GateError(
                f"危険判定ファイルの game {number} の flags の長さ {len(flags)} が "
                f"plies {plies_by_game[number]} と一致しません: {flags_path}"
            )
        flagged += sum(1 for v in flags if v)
        moves += len(flags)
    return {"danger_flagged": flagged, "danger_moves": moves}


# {
#   "責務": {"metric_value": "指定した指標の値を、有理数の割合として求める"},
#   "処理": ["指標名が既知か検査する", "局数または手の総数で割って割合を作る"],
#   "引数": {"name": "指標名（METRICS のいずれか）", "stats": "load_side と load_danger_stats が作った辞書（局数・手の総数が1以上であること）"},
#   "戻り値": {"value": "指標の値（Fraction）"},
#   "エラー": {"GateError": "未知の指標名のとき、または危険手率の分母が 0 のとき"}
# }
def metric_value(name: str, stats: dict) -> Fraction:
    if name == "win_rate":
        numerator = stats["a_win"]
    elif name == "time_forfeit_rate":
        numerator = stats["time_forfeit_loss"]
    elif name == DANGER_METRIC:
        # 危険手率は局数ではなく、手の総数を分母にする。
        if stats["danger_moves"] == 0:
            raise GateError("危険手率の分母（手の総数）が 0 です")
        return Fraction(stats["danger_flagged"], stats["danger_moves"])
    else:
        raise GateError(f"未知の指標です: {name}")
    return Fraction(numerator, stats["games"])


# {
#   "責務": {"has_metric_stats": "指標の値を求めるための元の数が、統計に揃っているか調べる"},
#   "処理": ["危険手率なら危険判定ファイルの集計があるか調べる", "それ以外の指標は常に揃っているとみなす"],
#   "引数": {"name": "指標名", "stats": "統計の辞書"},
#   "戻り値": {"available": "指標の値を求められるなら True"},
#   "エラー": {}
# }
def has_metric_stats(name: str, stats: dict) -> bool:
    if name == DANGER_METRIC:
        return "danger_moves" in stats
    return True


# {
#   "責務": {"improvement": "学習後の変化を、正なら改善を表す量として求める"},
#   "処理": ["低いほど良い指標なら before - after を返す", "高いほど良い指標なら after - before を返す"],
#   "引数": {"name": "指標名", "before": "学習前の値", "after": "学習後の値"},
#   "戻り値": {"gain": "改善量（正なら改善、負なら悪化）"},
#   "エラー": {}
# }
def improvement(name: str, before: Fraction, after: Fraction) -> Fraction:
    if LOWER_IS_BETTER[name]:
        return before - after
    return after - before


# {
#   "責務": {"describe_others": "目的指標以外の指標が悪化した場合に、理由欄へ書く文を作る"},
#   "処理": ["目的指標以外を順に調べる", "改善量が負のものを文にする"],
#   "引数": {"metric": "目的指標名", "before": "学習前の統計", "after": "学習後の統計"},
#   "戻り値": {"notes": "悪化した別指標の説明の配列"},
#   "エラー": {}
# }
def describe_others(metric: str, before: dict, after: dict) -> list[str]:
    notes = []
    for name in METRICS:
        if name == metric:
            continue
        # 危険判定ファイルを渡していない場合は、危険手率を別の指標として説明しない。
        if not has_metric_stats(name, before) or not has_metric_stats(name, after):
            continue
        b = metric_value(name, before)
        a = metric_value(name, after)
        if improvement(name, b, a) < 0:
            notes.append(
                f"別の指標 {name} は {float(b):.4f} から {float(a):.4f} へ悪化しました（判定には使いません）"
            )
    return notes


# {
#   "責務": {"judge": "目的指標だけを使い、採用か戻すかを決めて判定結果の辞書を作る"},
#   "処理": ["局数が min-games 未満なら判定不能にする", "目的指標の値と改善量を求める", "改善量が正かつ min-gain 以上なら adopt、それ以外は reject にする", "別の指標の悪化を理由欄に加える"],
#   "引数": {"metric": "目的指標名", "min_gain": "改善量の下限（Fraction）", "min_games": "必要な最少局数", "before": "学習前の統計", "after": "学習後の統計"},
#   "戻り値": {"result": "decision・metric・before_value・after_value・gain・games_before・games_after・reason を持つ辞書", "exit_code": "終了コード（adopt=0、reject=1、判定不能=2）"},
#   "エラー": {}
# }
def judge(metric: str, min_gain: Fraction, min_games: int, before: dict, after: dict) -> tuple[dict, int]:
    base = {
        "metric": metric,
        "games_before": before["games"],
        "games_after": after["games"],
    }
    # 両方の局数が足りない時は、少ない対局結果で判定しない。
    if before["games"] < min_games or after["games"] < min_games:
        result = {
            "decision": "undetermined",
            **base,
            "before_value": None,
            "after_value": None,
            "gain": None,
            "reason": (
                f"局数が足りないため判定しません（before={before['games']}、"
                f"after={after['games']}、必要な min-games={min_games}）"
            ),
        }
        return result, EXIT_UNDETERMINED

    # 危険手率は手の総数が分母なので、どちらかの手の総数が 0 なら判定しない。
    if metric == DANGER_METRIC and (before["danger_moves"] == 0 or after["danger_moves"] == 0):
        result = {
            "decision": "undetermined",
            **base,
            "before_value": None,
            "after_value": None,
            "gain": None,
            "reason": (
                f"危険手率の分母（手の総数）が 0 のため判定しません（before={before['danger_moves']}、"
                f"after={after['danger_moves']}）"
            ),
        }
        return result, EXIT_UNDETERMINED

    before_value = metric_value(metric, before)
    after_value = metric_value(metric, after)
    gain = improvement(metric, before_value, after_value)
    # 改善していない（gain が 0 以下）更新は、min-gain が 0 でも採用しない。
    if gain > 0 and gain >= min_gain:
        decision = "adopt"
        exit_code = EXIT_ADOPT
        reason = f"{metric} が {float(gain):.4f} 改善し、min-gain {float(min_gain):.4f} 以上です"
    else:
        decision = "reject"
        exit_code = EXIT_REJECT
        if gain <= 0:
            reason = f"{metric} は改善しませんでした（改善量 {float(gain):.4f}）"
        else:
            reason = f"{metric} の改善量 {float(gain):.4f} が min-gain {float(min_gain):.4f} 未満です"

    notes = describe_others(metric, before, after)
    if notes:
        reason = reason + "。" + "。".join(notes)
    result = {
        "decision": decision,
        **base,
        "before_value": float(before_value),
        "after_value": float(after_value),
        "gain": float(gain),
        "reason": reason,
    }
    return result, exit_code


# {
#   "責務": {"parse_guard": "--guard の値 METRIC=TOL を、指標名と許容量の組にする"},
#   "処理": ["= で 1 回だけ分ける", "指標名が METRICS に含まれるか検査する", "許容量を Fraction にして 0 以上か検査する"],
#   "引数": {"text": "METRIC=TOL 形式の文字列（TOL は 0 以上の数）"},
#   "戻り値": {"guard": "(指標名, 許容量) の組"},
#   "エラー": {"argparse.ArgumentTypeError": "形式、指標名、許容量が不正なとき"}
# }
def parse_guard(text: str) -> tuple[str, Fraction]:
    if text.count("=") != 1:
        raise argparse.ArgumentTypeError(f"安全指標は METRIC=TOL の形式で指定してください: {text!r}")
    name, raw = text.split("=", 1)
    if name not in METRICS:
        raise argparse.ArgumentTypeError(f"未知の安全指標です: {name!r}（使えるのは {', '.join(METRICS)}）")
    try:
        tolerance = Fraction(raw)
    except (ValueError, ZeroDivisionError) as exc:
        raise argparse.ArgumentTypeError(f"許容量が数ではありません: {raw!r}") from exc
    if tolerance < 0:
        raise argparse.ArgumentTypeError(f"許容量は 0 以上である必要があります: {raw!r}")
    return name, tolerance


# {
#   "責務": {"judge_guards": "目的指標の判定に、安全指標の悪化の禁止を加えて採用か差し戻しを決める"},
#   "処理": [
#     "judge で目的指標を判定する。判定不能ならそのまま返す",
#     "目的指標が採用でなければ、その判定を返す",
#     "各安全指標について、改善量が -許容量 より悪ければ差し戻しにする",
#     "全ての安全指標が許容内なら、目的指標の採用を返す"
#   ],
#   "引数": {
#     "metric": "目的指標名（METRICS のいずれか）",
#     "min_gain": "目的指標の採用に必要な改善量の下限（0 以上）",
#     "min_games": "before と after の両方に必要な最少局数（1 以上）",
#     "before": "学習前の統計",
#     "after": "学習後の統計",
#     "guards": "安全指標名から許容する悪化量（0 以上の Fraction）への辞書。空なら安全指標なし"
#   },
#   "戻り値": {"result": "判定結果の辞書（decision・reason などを持つ）", "code": "終了コード（採用 0、差し戻し 1、判定不能 2）"},
#   "副作用": {},
#   "エラー": {"GateError": "安全指標が未知、許容量が負、または指標の値を求められないとき"}
# }
def judge_guards(
    metric: str,
    min_gain: Fraction,
    min_games: int,
    before: dict,
    after: dict,
    guards: dict,
) -> tuple[dict, int]:
    for name, tolerance in guards.items():
        if name not in METRICS:
            raise GateError(f"未知の安全指標です: {name}")
        if name == metric:
            raise GateError(f"安全指標に目的指標 {name} は指定できません")
        if tolerance < 0:
            raise GateError(f"安全指標の許容量は負にできません: {name}")
    result, code = judge(metric, min_gain, min_games, before, after)
    if result["decision"] != "adopt":
        return result, code
    for name, tolerance in guards.items():
        before_value = metric_value(name, before)
        after_value = metric_value(name, after)
        gain = improvement(name, before_value, after_value)
        if gain < -tolerance:
            result = {
                **result,
                "decision": "reject",
                "reason": (
                    f"目的指標 {metric} は採用できますが、安全指標 {name} が許容量 "
                    f"{float(tolerance):.4f} を超えて悪化したため差し戻します（変化量 {float(gain):.4f}）"
                ),
            }
            return result, EXIT_REJECT
    return result, code


# {
#   "責務": {"build_parser": "adoption_gate の CLI 引数を定義する"},
#   "処理": ["必須の引数を定義する", "指標は既定値なしで METRICS に限定する", "min-gain と min-games は値を検査する", "危険判定ファイルの引数を定義する（指標の組み合わせは main で検査する）"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="学習前後の対局結果から、更新を採用するか戻すかを判定します。"
    )
    parser.add_argument("--before", required=True, type=Path, metavar="summary.json", help="学習前の summary.json（同じフォルダの games.jsonl を読む）")
    parser.add_argument("--after", required=True, type=Path, metavar="summary.json", help="学習後の summary.json（同じフォルダの games.jsonl を読む）")
    parser.add_argument("--metric", required=True, choices=METRICS, help="判定に使う指標（既定値はありません）")
    parser.add_argument("--min-gain", required=True, type=parse_min_gain, help="採用に必要な改善量の下限（0 以上の数）")
    parser.add_argument("--min-games", required=True, type=parse_min_games, help="before と after の両方に必要な最少局数（1 以上）")
    parser.add_argument("--danger-flags-before", type=Path, metavar="JSON", default=None, help="学習前の危険判定ファイル（dangerous_move_rate のときだけ必須）")
    parser.add_argument("--danger-flags-after", type=Path, metavar="JSON", default=None, help="学習後の危険判定ファイル（dangerous_move_rate のときだけ必須）")
    parser.add_argument("--guard", action="append", default=[], type=parse_guard, metavar="METRIC=TOL", help="安全指標と許容量（悪化量の上限、0 以上）。複数回指定できる。指定がなければ安全指標は見ない")
    return parser


# {
#   "責務": {"main": "CLI を実行し、判定結果の JSON を標準出力へ出して終了コードを返す"},
#   "処理": ["引数を解析する（--guard は同じ指標を 2 回指定できないよう検査する）", "危険判定ファイルは目的指標か安全指標に dangerous_move_rate があるときだけ必須、それ以外では禁止として検査する", "学習前後の統計を読む", "危険手率を使うときは危険判定ファイルを読む", "judge_guards で目的指標と安全指標を判定する", "判定結果を JSON で出す", "入力の不備や判定不能は標準エラーへ出し終了コード2を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（adopt=0、reject=1、判定不能=2）"},
#   "エラー": {"GateError": "入力の読み込み・検査に失敗したとき（終了コード2）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    guards: dict = {}
    for name, tolerance in args.guard:
        if name in guards:
            parser.error(f"安全指標 {name} は 1 回だけ指定してください")
        guards[name] = tolerance
    # 危険手率は目的指標でも安全指標でも使うときだけ、危険判定ファイルが要る。
    uses_danger = args.metric == DANGER_METRIC or DANGER_METRIC in guards
    has_danger_flags = args.danger_flags_before is not None or args.danger_flags_after is not None
    if uses_danger:
        if args.danger_flags_before is None or args.danger_flags_after is None:
            parser.error("dangerous_move_rate を使うときは --danger-flags-before と --danger-flags-after の両方が必要です")
    elif has_danger_flags:
        parser.error("--danger-flags-before と --danger-flags-after は dangerous_move_rate を使うときだけ指定できます")
    try:
        before = load_side(args.before)
        after = load_side(args.after)
        if uses_danger:
            before.update(load_danger_stats(args.before.parent, args.danger_flags_before))
            after.update(load_danger_stats(args.after.parent, args.danger_flags_after))
        result, code = judge_guards(args.metric, args.min_gain, args.min_games, before, after, guards)
    except GateError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_UNDETERMINED
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return code


if __name__ == "__main__":
    sys.exit(main())
