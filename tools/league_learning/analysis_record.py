#!/usr/bin/env python3
"""games.jsonl から、danger_flags.py が読む解析記録（JSON Lines）を作る CLI。

評価値・駒損・玉の安全度低下は、このツールでは計算しない。局面（USI の position 文字列）を
標準入力に渡すと数値を標準出力に返す外部コマンドから受け取る。既定のコマンドは持たない。
"""

from __future__ import annotations

import argparse
import json
import math
import shlex
import subprocess
import sys
from pathlib import Path

# 終了コード。入力・外部コマンドの失敗は 2 を返す（成功は 0）。
EXIT_OK = 0
EXIT_INPUT_ERROR = 2


# {
#   "責務": {"AnalysisRecordError": "入力の不備・外部コマンドの失敗・書き出せない状態を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"AnalysisRecordError": "読み込み・外部コマンド実行・書き出しに失敗したとき送出される"}
# }
class AnalysisRecordError(Exception):
    pass


# {
#   "責務": {"load_games": "games.jsonl を読み、局ごとの局番号・開始手・指し手にする"},
#   "処理": ["空行を飛ばして1行ずつ JSON として読む", "game が整数、plies が 0 以上の整数か検査する", "opening_moves と moves が文字列の配列か検査する", "len(moves) が plies と一致するか検査する", "局番号の重複を拒否する"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"games": "(game, opening_moves, moves) のリスト（ファイルの順）"},
#   "エラー": {"AnalysisRecordError": "読めない・JSON でない・項目が不正・重複・局が無いとき"}
# }
def load_games(path: Path) -> list[tuple[int, list[str], list[str]]]:
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
    except OSError as error:
        raise AnalysisRecordError(f"games.jsonl を読めません: {path} ({error})") from error
    games: list[tuple[int, list[str], list[str]]] = []
    seen: set[int] = set()
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        where = f"games.jsonl の {number} 行目"
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise AnalysisRecordError(f"{where} が JSON ではありません: {path}") from error
        if not isinstance(row, dict):
            raise AnalysisRecordError(f"{where} がオブジェクトではありません: {path}")
        game = row.get("game")
        plies = row.get("plies")
        if isinstance(game, bool) or not isinstance(game, int):
            raise AnalysisRecordError(f"{where} の game が整数ではありません: {path}")
        if isinstance(plies, bool) or not isinstance(plies, int) or plies < 0:
            raise AnalysisRecordError(f"{where} の plies が 0 以上の整数ではありません: {path}")
        opening = row.get("opening_moves", [])
        moves = row.get("moves")
        for name, value in (("opening_moves", opening), ("moves", moves)):
            if not isinstance(value, list) or not all(isinstance(m, str) and m for m in value):
                raise AnalysisRecordError(f"{where} の {name} が文字列の配列ではありません: {path}")
        if len(moves) != plies:
            raise AnalysisRecordError(f"{where} の moves の長さが plies と一致しません: {path}")
        if game in seen:
            raise AnalysisRecordError(f"games.jsonl の局番号が重複しています: {game} ({path})")
        seen.add(game)
        games.append((game, opening, moves))
    if not games:
        raise AnalysisRecordError(f"games.jsonl に局がありません: {path}")
    return games


# {
#   "責務": {"build_position": "開始手と指し手の先頭 ply 手から、USI の position コマンドの文字列を作る"},
#   "処理": ["startpos から opening_moves と moves[:ply] を順に並べる", "手が無ければ moves を付けない"],
#   "引数": {"opening": "開始局面を作る手", "moves": "対局中の指し手", "ply": "対局中の指し手を何手進めるか（0..len(moves)）"},
#   "戻り値": {"position": "例: position startpos moves 7g7f 3c3d"}
# }
def build_position(opening: list[str], moves: list[str], ply: int) -> str:
    all_moves = list(opening) + list(moves[:ply])
    if not all_moves:
        return "position startpos"
    return "position startpos moves " + " ".join(all_moves)


# {
#   "責務": {"run_number_command": "外部コマンドに局面を渡し、標準出力の数値を読む"},
#   "処理": ["コマンド文字列を shlex で分割し、シェルを介さず実行する", "局面を標準入力に渡す", "終了コード 0 を検査する", "標準出力を有限の数として読む"],
#   "引数": {"command": "分割前のコマンド文字列", "position": "USI の position 文字列", "label": "エラー文に出すコマンドの名前"},
#   "戻り値": {"value": "有限の float"},
#   "エラー": {"AnalysisRecordError": "起動できない・終了コードが 0 でない・数でない・nan/inf のとき"}
# }
def run_number_command(command: str, position: str, label: str) -> float:
    try:
        argv = shlex.split(command)
    except ValueError as error:
        raise AnalysisRecordError(f"{label} のコマンドを分割できません: {error}") from error
    if not argv:
        raise AnalysisRecordError(f"{label} のコマンドが空です")
    try:
        result = subprocess.run(
            argv, input=position + "\n", capture_output=True, text=True, check=False
        )
    except OSError as error:
        raise AnalysisRecordError(f"{label} を起動できません: {error}") from error
    if result.returncode != 0:
        raise AnalysisRecordError(f"{label} が終了コード {result.returncode} で失敗しました")
    text = result.stdout.strip()
    try:
        value = float(text)
    except ValueError as error:
        raise AnalysisRecordError(f"{label} の出力が数ではありません: {text!r}") from error
    if not math.isfinite(value):
        raise AnalysisRecordError(f"{label} の出力が有限の数ではありません: {text!r}")
    return value


# {
#   "責務": {"to_json_number": "整数値の float を整数にして、JSON の見た目を安定させる"},
#   "処理": ["整数値なら int にする", "それ以外はそのまま返す"],
#   "引数": {"value": "有限の float"},
#   "戻り値": {"number": "int または float"}
# }
def to_json_number(value: float) -> int | float:
    return int(value) if value.is_integer() else value


# {
#   "責務": {"build_records": "全局・全手の解析記録の行を作る"},
#   "処理": ["各局で ply 0..plies の局面の評価を1回ずつ取る", "ply-1 の局面の評価を eval_before_cp にする（手番は指す側なので符号はそのまま）", "ply の局面の評価を -1 倍して eval_after_cp にする（手番が相手に替わるため、指した側から見た値に揃える）", "ply の局面で material・king safety のコマンドを呼び、そのまま記録する"],
#   "引数": {"games": "load_games の戻り値", "eval_cmd": "評価コマンド", "material_cmd": "駒損コマンド", "king_safety_cmd": "玉の安全度低下コマンド"},
#   "戻り値": {"rows": "danger_flags.py の解析記録の辞書のリスト（局の順、ply 昇順）"},
#   "エラー": {"AnalysisRecordError": "外部コマンドの失敗（最初の失敗で止める）"},
#   "補足": "eval_cmd は局面の手番側から見た cp を返す（USI の score cp と同じ）。material/king safety は『手を指した側の損失』を局面（指した後）に対して返す。"
# }
def build_records(
    games: list[tuple[int, list[str], list[str]]],
    eval_cmd: str,
    material_cmd: str,
    king_safety_cmd: str,
) -> list[dict]:
    rows: list[dict] = []
    for game, opening, moves in games:
        # 手番側から見た評価を、局面ごとに1回だけ取る。
        evals = [
            run_number_command(eval_cmd, build_position(opening, moves, ply), "eval-cmd")
            for ply in range(len(moves) + 1)
        ]
        for ply in range(1, len(moves) + 1):
            position = build_position(opening, moves, ply)
            rows.append(
                {
                    "game": game,
                    "ply": ply,
                    "eval_before_cp": to_json_number(evals[ply - 1]),
                    # -0.0 を避けるため 0 から引く。
                    "eval_after_cp": to_json_number(0.0 - evals[ply]),
                    "material_loss": to_json_number(run_number_command(material_cmd, position, "material-cmd")),
                    "king_safety_drop_cp": to_json_number(
                        run_number_command(king_safety_cmd, position, "king-safety-cmd")
                    ),
                }
            )
    return rows


# {
#   "責務": {"write_records": "解析記録を新規ファイルとして書き出す。既存のファイルは上書きしない"},
#   "処理": ["既存のファイルがあればエラーにする", "排他的な新規作成で開く", "1行1局面の JSON として書く", "書き込みに失敗したら途中のファイルを消す"],
#   "引数": {"path": "出力先", "rows": "build_records の戻り値"},
#   "戻り値": {},
#   "エラー": {"AnalysisRecordError": "既存のファイルがある・書き出せないとき"},
#   "副作用": {"path": "新規の JSON Lines ファイルを作る"}
# }
def write_records(path: Path, rows: list[dict]) -> None:
    if path.exists():
        raise AnalysisRecordError(f"出力先が既にあるため上書きしません: {path}")
    try:
        with open(path, "x", encoding="utf-8") as f:
            for row in rows:
                f.write(json.dumps(row, ensure_ascii=False) + "\n")
    except OSError as error:
        # 自分が作った部分ファイルだけを消す（既存で失敗した場合は FileExistsError なので消さない）。
        if not isinstance(error, FileExistsError):
            path.unlink(missing_ok=True)
        raise AnalysisRecordError(f"解析記録を書けません: {path} ({error})") from error


# {
#   "責務": {"build_parser": "analysis_record の CLI 引数を定義する"},
#   "処理": ["すべての引数を既定値なしで必須にする"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="games.jsonl から解析記録を作ります。数値は外部コマンドから受け取ります（既定のコマンドはありません）。"
    )
    parser.add_argument("--games", required=True, type=Path, metavar="JSONL", help="対局記録 games.jsonl")
    parser.add_argument("--out", required=True, type=Path, metavar="JSONL", help="出力する解析記録（既存なら上書きせずエラー）")
    parser.add_argument("--eval-cmd", required=True, help="局面を標準入力、手番側から見た cp を標準出力に返すコマンド")
    parser.add_argument("--material-cmd", required=True, help="局面（指した後）を標準入力、指した側の駒損を標準出力に返すコマンド")
    parser.add_argument("--king-safety-cmd", required=True, help="局面（指した後）を標準入力、指した側の玉の安全度低下(cp)を標準出力に返すコマンド")
    return parser


# {
#   "責務": {"main": "CLI を実行し、解析記録を書き出して終了コードを返す"},
#   "処理": ["引数を解析する", "出力先が既にあればエラーにする", "games.jsonl を読む", "全記録をメモリ上で作ってから書き出す（途中失敗で部分ファイルを残さない）", "失敗は標準エラーへ出し終了コード2を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功0、失敗2）"}
# }
def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.out.exists():
            raise AnalysisRecordError(f"出力先が既にあるため上書きしません: {args.out}")
        games = load_games(args.games)
        rows = build_records(games, args.eval_cmd, args.material_cmd, args.king_safety_cmd)
        write_records(args.out, rows)
    except AnalysisRecordError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INPUT_ERROR
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
