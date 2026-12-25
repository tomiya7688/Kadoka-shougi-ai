#!/usr/bin/env python3
"""局ごとの解析記録から危険手の判定ファイルを作る CLI。

悪手ラベル生成器（tools/bad_move_label）と同じ3条件（評価の急落・駒損・玉の安全度の低下）で
危険手を判定し、adoption_gate の --danger-flags-before / --danger-flags-after が読む形式で書き出す。
閾値は必ず指定する。既定値は持たない。
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from fractions import Fraction
from pathlib import Path

# 終了コード。入力の不備は 2 を返す（成功は 0）。
EXIT_OK = 0
EXIT_INPUT_ERROR = 2
# 解析記録の数値項目。
NUMERIC_FIELDS = ("eval_before_cp", "eval_after_cp", "material_loss", "king_safety_drop_cp")
# 危険の条件名。悪手ラベル生成器（C++）の reasons と同じ名前・同じ順序で使う。
KNOWN_REASONS = ("eval_drop", "material_loss", "king_safety_drop")
# 閾値の引数名（dest 名と同じ）。判定関数の thresholds の鍵にもなる。
THRESHOLD_NAMES = (
    "eval_drop_threshold_cp",
    "material_loss_threshold",
    "king_safety_drop_threshold_cp",
)


# {
#   "責務": {"DangerFlagError": "入力の不備や書き出せない状態を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"DangerFlagError": "入力の読み込み・検査・書き出しに失敗したとき送出される"}
# }
class DangerFlagError(Exception):
    pass


# {
#   "責務": {"parse_threshold": "閾値の引数を、誤差の無い有理数として読む"},
#   "処理": ["10進数の数として読む（nan・inf は数として読めないので拒否される）", "0 以上か検査する"],
#   "引数": {"text": "コマンドラインで渡された文字列"},
#   "戻り値": {"threshold": "Fraction の閾値（0 以上の有限数）"},
#   "エラー": {"ArgumentTypeError": "数として読めない、または負の値のとき"}
# }
def parse_threshold(text: str) -> Fraction:
    try:
        value = Fraction(text)
    except (ValueError, ZeroDivisionError) as error:
        raise argparse.ArgumentTypeError("閾値は有限の数で指定してください") from error
    if value < 0:
        raise argparse.ArgumentTypeError("閾値は 0 以上で指定してください")
    return value


# {
#   "責務": {"to_exact_number": "JSON の数を、誤差の無い有理数として読む"},
#   "処理": ["bool を除く整数か実数かを検査する", "実数は有限かを検査する", "実数は 10 進表記の値として読む（0.3 を 3/10 とみなす）"],
#   "引数": {"value": "JSON から読んだ値", "where": "エラー文に出す場所の説明"},
#   "戻り値": {"number": "Fraction の値"},
#   "エラー": {"DangerFlagError": "数でない、または有限でない（nan・inf）とき"}
# }
def to_exact_number(value: object, where: str) -> Fraction:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise DangerFlagError(f"{where} が数ではありません")
    if isinstance(value, float):
        if not math.isfinite(value):
            raise DangerFlagError(f"{where} が有限の数ではありません")
        # repr は JSON の 10 進表記に近い形を返すので、0.3 は 3/10 として扱う。
        return Fraction(repr(value))
    return Fraction(value)


# {
#   "責務": {"danger_reasons": "1手の解析記録が満たす危険の条件を、悪手ラベル生成器と同じ名前の一覧で返す"},
#   "処理": ["評価の急落量（eval_before_cp - eval_after_cp）が閾値以上なら eval_drop を入れる", "駒損が閾値以上なら material_loss を入れる", "玉の安全度の低下量が閾値以上なら king_safety_drop を入れる", "固定の順（KNOWN_REASONS の順）で返す"],
#   "引数": {"record": "eval_before_cp・eval_after_cp・material_loss・king_safety_drop_cp を持つ辞書（数は Fraction か整数）", "thresholds": "eval_drop_threshold_cp・material_loss_threshold・king_safety_drop_threshold_cp を持つ辞書（0 以上の数）"},
#   "戻り値": {"reasons": "満たした条件名のリスト（0件なら非危険）"},
#   "エラー": {},
#   "補足": "閾値ちょうどは満たす、閾値未満は満たさない（>= で比べる）。悪手ラベル生成器（C++）の reasons と同じ比較・同じ名前を使う。"
# }
def danger_reasons(record: dict, thresholds: dict) -> list[str]:
    reasons = []
    if record["eval_before_cp"] - record["eval_after_cp"] >= thresholds["eval_drop_threshold_cp"]:
        reasons.append("eval_drop")
    if record["material_loss"] >= thresholds["material_loss_threshold"]:
        reasons.append("material_loss")
    if record["king_safety_drop_cp"] >= thresholds["king_safety_drop_threshold_cp"]:
        reasons.append("king_safety_drop")
    return reasons


# {
#   "責務": {"is_dangerous": "1手の解析記録が、3条件のどれかを満たすか判定する"},
#   "処理": ["danger_reasons の結果が空でないかを返す"],
#   "引数": {"record": "danger_reasons と同じ辞書", "thresholds": "danger_reasons と同じ閾値の辞書"},
#   "戻り値": {"dangerous": "危険手なら True"},
#   "エラー": {},
#   "補足": "閾値ちょうどは危険、閾値未満は非危険とする（>= で比べる）。"
# }
def is_dangerous(record: dict, thresholds: dict) -> bool:
    return bool(danger_reasons(record, thresholds))


# {
#   "責務": {"cross_check_labels": "解析記録から決まる危険の条件と、悪手ラベル生成器の候補を局面ごとに照合し、食い違いを返す"},
#   "処理": ["ラベル行の game・ply・reasons の形を検査する（reasons は既知の名前だけ・空でなく・重複なし）", "同じ局面のラベルが2つ以上あれば拒否する", "解析記録の全局面について danger_reasons を求め、ラベルの条件の集合（順序を除く）と比べる", "解析記録に無い局面のラベルも食い違いとして集める", "局番号・手数の昇順に並べる"],
#   "引数": {"records_by_game": "load_analysis の戻り値", "label_rows": "悪手ラベルの行の list（各行は game・ply・reasons を持つ辞書）", "thresholds": "閾値の辞書（Fraction）"},
#   "戻り値": {"mismatches": "食い違いの辞書の list（game・ply・expected・actual。expected と actual は名前のソート済み list。ラベルが無い局面の actual は空）"},
#   "エラー": {"DangerFlagError": "ラベル行の形が不正、または同じ局面のラベルが重複するとき"},
#   "補足": "ラベルの閾値は生成器の設定と同じ値を使うこと。数値の比較は Fraction で行う。"
# }
def cross_check_labels(records_by_game: dict, label_rows: list, thresholds: dict) -> list[dict]:
    labels: dict[tuple[int, int], list[str]] = {}
    for index, row in enumerate(label_rows, start=1):
        where = f"悪手ラベルの {index} 行目"
        if not isinstance(row, dict):
            raise DangerFlagError(f"{where} がオブジェクトではありません")
        game = row.get("game")
        ply = row.get("ply")
        reasons = row.get("reasons")
        if isinstance(game, bool) or not isinstance(game, int):
            raise DangerFlagError(f"{where} の game が整数ではありません")
        if isinstance(ply, bool) or not isinstance(ply, int) or ply < 1:
            raise DangerFlagError(f"{where} の ply が 1 以上の整数ではありません")
        if not isinstance(reasons, list) or not reasons:
            raise DangerFlagError(f"{where} の reasons が空でない一覧ではありません")
        for reason in reasons:
            if not isinstance(reason, str) or reason not in KNOWN_REASONS:
                raise DangerFlagError(f"{where} の reasons に未知の条件があります: {reason!r}")
        if len(set(reasons)) != len(reasons):
            raise DangerFlagError(f"{where} の reasons に重複があります")
        if (game, ply) in labels:
            raise DangerFlagError(f"悪手ラベルの局 {game} の手数 {ply} が重複しています")
        labels[(game, ply)] = sorted(reasons)
    mismatches = []
    for game in sorted(records_by_game):
        for ply in sorted(records_by_game[game]):
            expected = sorted(danger_reasons(records_by_game[game][ply], thresholds))
            actual = labels.pop((game, ply), [])
            if expected != actual:
                mismatches.append({"game": game, "ply": ply, "expected": expected, "actual": actual})
    # 解析記録に無い局面のラベルは、照合できないので食い違いにする。
    for (game, ply), actual in labels.items():
        mismatches.append({"game": game, "ply": ply, "expected": [], "actual": actual})
    return sorted(mismatches, key=lambda item: (item["game"], item["ply"]))


# {
#   "責務": {"load_analysis": "解析記録（JSON Lines）を読み、局・手数ごとの数値にする"},
#   "処理": ["空行を飛ばして1行ずつ JSON として読む", "game と ply が整数か検査する（ply は 1 以上）", "数値項目を検査して Fraction にする", "同じ局・手数の重複を拒否する"],
#   "引数": {"path": "解析記録のファイルパス"},
#   "戻り値": {"records": "局番号→手数→解析記録（数値は Fraction）の辞書"},
#   "エラー": {"DangerFlagError": "読めない、JSON でない、項目が不正、または重複があるとき"}
# }
def load_analysis(path: Path) -> dict[int, dict[int, dict]]:
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
    except OSError as error:
        raise DangerFlagError(f"解析記録を読めません: {path} ({error})") from error
    records: dict[int, dict[int, dict]] = {}
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise DangerFlagError(f"解析記録の {number} 行目が JSON ではありません: {path}") from error
        where = f"解析記録の {number} 行目"
        if not isinstance(row, dict):
            raise DangerFlagError(f"{where} がオブジェクトではありません: {path}")
        game = row.get("game")
        ply = row.get("ply")
        if isinstance(game, bool) or not isinstance(game, int):
            raise DangerFlagError(f"{where} の game が整数ではありません: {path}")
        if isinstance(ply, bool) or not isinstance(ply, int) or ply < 1:
            raise DangerFlagError(f"{where} の ply が 1 以上の整数ではありません: {path}")
        if game in records and ply in records[game]:
            raise DangerFlagError(f"解析記録の局 {game} の手数 {ply} が重複しています: {path}")
        record = {}
        for field in NUMERIC_FIELDS:
            if field not in row:
                raise DangerFlagError(f"{where} に {field} がありません: {path}")
            record[field] = to_exact_number(row[field], f"{where} の {field}")
        records.setdefault(game, {})[ply] = record
    return records


# {
#   "責務": {"load_games_plies": "games.jsonl を読み、局ごとの手数（plies）にする"},
#   "処理": ["空行を飛ばして1行ずつ JSON として読む", "game が整数、plies が 0 以上の整数か検査する", "同じ局番号の重複を拒否する"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"plies_by_game": "局番号→手数の辞書"},
#   "エラー": {"DangerFlagError": "読めない、JSON でない、項目が不正、または局番号が重複するとき"}
# }
def load_games_plies(path: Path) -> dict[int, int]:
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.readlines()
    except OSError as error:
        raise DangerFlagError(f"games.jsonl を読めません: {path} ({error})") from error
    plies_by_game: dict[int, int] = {}
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise DangerFlagError(f"games.jsonl の {number} 行目が JSON ではありません: {path}") from error
        where = f"games.jsonl の {number} 行目"
        if not isinstance(row, dict):
            raise DangerFlagError(f"{where} がオブジェクトではありません: {path}")
        game = row.get("game")
        plies = row.get("plies")
        if isinstance(game, bool) or not isinstance(game, int):
            raise DangerFlagError(f"{where} の game が整数ではありません: {path}")
        if isinstance(plies, bool) or not isinstance(plies, int) or plies < 0:
            raise DangerFlagError(f"{where} の plies が 0 以上の整数ではありません: {path}")
        if game in plies_by_game:
            raise DangerFlagError(f"games.jsonl の局番号が重複しています: {game} ({path})")
        plies_by_game[game] = plies
    return plies_by_game


# {
#   "責務": {"build_output": "解析記録と games.jsonl を照合し、判定ファイルの内容を作る"},
#   "処理": ["両方が空なら拒否する", "局の集合が一致するか検査する", "各局の手数が 1 からの連番かつ plies と一致するか検査する", "手の順に is_dangerous で flags を作る", "局番号の昇順に並べる"],
#   "引数": {"records_by_game": "load_analysis の戻り値", "plies_by_game": "load_games_plies の戻り値", "thresholds": "閾値の辞書（Fraction）"},
#   "戻り値": {"output": "{\"games\": [{\"game\": 整数, \"flags\": [真偽値, ...]}]} の辞書"},
#   "エラー": {"DangerFlagError": "局の集合・手数・連番が一致しないとき、または入力が空のとき"}
# }
def build_output(
    records_by_game: dict[int, dict[int, dict]],
    plies_by_game: dict[int, int],
    thresholds: dict,
) -> dict:
    if not records_by_game or not plies_by_game:
        raise DangerFlagError("解析記録または games.jsonl に局がありません")
    # 局の集合が違うなら、どちらが正しいか決められないので作らない。
    if set(records_by_game) != set(plies_by_game):
        raise DangerFlagError(
            f"解析記録の局の集合が games.jsonl と一致しません "
            f"(解析記録={sorted(records_by_game)}, games.jsonl={sorted(plies_by_game)})"
        )
    games = []
    for game in sorted(plies_by_game):
        ply_map = records_by_game[game]
        # 手数は 1 から欠けなく続く必要がある。
        if sorted(ply_map) != list(range(1, len(ply_map) + 1)):
            raise DangerFlagError(f"解析記録の局 {game} の手数に欠けがあります（1 から連番ではありません）")
        if len(ply_map) != plies_by_game[game]:
            raise DangerFlagError(
                f"解析記録の局 {game} の手数 {len(ply_map)} が games.jsonl の plies "
                f"{plies_by_game[game]} と一致しません"
            )
        flags = [is_dangerous(ply_map[ply], thresholds) for ply in range(1, len(ply_map) + 1)]
        games.append({"game": game, "flags": flags})
    return {"games": games}


# {
#   "責務": {"write_output": "判定ファイルを新規に書き出す。既存のファイルは上書きしない"},
#   "処理": ["既存のファイルがあればエラーにする", "排他的な新規作成で開く", "JSON として書く"],
#   "引数": {"path": "出力先の JSON ファイル", "output": "build_output の戻り値"},
#   "戻り値": {},
#   "エラー": {"DangerFlagError": "既存のファイルがあるとき、または書き出せないとき"},
#   "副作用": {"path": "新規の JSON ファイルを作る"}
# }
def write_output(path: Path, output: dict) -> None:
    if path.exists():
        raise DangerFlagError(f"出力先が既にあるため上書きしません: {path}")
    try:
        # mode "x" は既存ファイルがあれば失敗するので、確認後の競合でも上書きしない。
        with open(path, "x", encoding="utf-8") as f:
            json.dump(output, f, ensure_ascii=False, indent=2)
            f.write("\n")
    except OSError as error:
        raise DangerFlagError(f"判定ファイルを書けません: {path} ({error})") from error


# {
#   "責務": {"build_parser": "danger_flags の CLI 引数を定義する"},
#   "処理": ["必須の入力と出力を定義する", "3つの閾値は既定値なしで必須にする", "閾値は parse_threshold で検査する"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="局ごとの解析記録から、危険手の判定ファイルを作ります（既定値はありません）。"
    )
    parser.add_argument("--analysis", required=True, type=Path, metavar="JSONL", help="局面ごとの解析記録（JSON Lines）")
    parser.add_argument("--eval-drop-threshold-cp", required=True, type=parse_threshold, help="評価の急落（before - after）の閾値（0 以上の数）")
    parser.add_argument("--material-loss-threshold", required=True, type=parse_threshold, help="駒損の閾値（0 以上の数）")
    parser.add_argument("--king-safety-drop-threshold-cp", required=True, type=parse_threshold, help="玉の安全度の低下量の閾値（0 以上の数）")
    parser.add_argument("--out", required=True, type=Path, metavar="JSON", help="出力する判定ファイル（既存なら上書きせずエラー）")
    parser.add_argument("--games-file", required=True, type=Path, metavar="JSONL", help="照合に使う games.jsonl")
    return parser


# {
#   "責務": {"main": "CLI を実行し、判定ファイルを書き出して終了コードを返す"},
#   "処理": ["引数を解析する", "出力先が既にあればエラーにする", "games.jsonl と解析記録を読む", "照合して判定ファイルの内容を作る", "新規ファイルとして書き出す", "入力の不備は標準エラーへ出し終了コード2を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功は0、入力の不備は2）"},
#   "エラー": {"DangerFlagError": "入力の不備・書き出し失敗（終了コード2として扱う）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        if args.out.exists():
            raise DangerFlagError(f"出力先が既にあるため上書きしません: {args.out}")
        thresholds = {name: getattr(args, name) for name in THRESHOLD_NAMES}
        plies_by_game = load_games_plies(args.games_file)
        records_by_game = load_analysis(args.analysis)
        output = build_output(records_by_game, plies_by_game, thresholds)
        write_output(args.out, output)
    except DangerFlagError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INPUT_ERROR
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
