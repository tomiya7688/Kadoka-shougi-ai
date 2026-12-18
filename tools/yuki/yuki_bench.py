#!/usr/bin/env python3
"""雪の村の死神ユキムラの固定局面ベンチマーク（Issue #305 完了条件「fixed-position benchmark」）。

固定局面（1行1局面の JSONL: {"id", "features", "label"}）に対して整数 NNUE の評価値を求め、
誤差・符号一致率・出力のハッシュを報告する。出力ハッシュは同じ重みと局面なら必ず同じ値になる。
符号一致率は |label| が min_abs 以上の局面だけで測る。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from yuki_nnue import NnueError, load_network

BENCH_FORMAT = "kadoka.yuki_fixed_bench.v1"
EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"BenchError": "ベンチマーク入力の不備（局面の形式・閾値）を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"BenchError": "局面の読込・検査に失敗したとき、または閾値が不正なとき送出される"}
# }
class BenchError(Exception):
    pass


# {
#   "責務": {"load_positions": "固定局面の JSONL を読み、id・features・label を検査する"},
#   "処理": ["各行を JSON として読む", "id が文字列か、features が範囲内で重複しない整数の配列か、label が整数か検査する", "id の重複を検査する"],
#   "引数": {"path": "固定局面のパス", "feature_count": "入力特徴の総数"},
#   "戻り値": {"positions": "検査済みの局面の辞書のリスト"},
#   "エラー": {"BenchError": "読めない、形式が不正、または id が重複するとき"}
# }
def load_positions(path: Path, feature_count: int) -> list[dict]:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as error:
        raise BenchError(f"固定局面を読めません: {path} ({error})") from error
    positions: list[dict] = []
    ids: set[str] = set()
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise BenchError(f"固定局面の {number} 行目が JSON ではありません") from error
        if not isinstance(row, dict) or not isinstance(row.get("id"), str):
            raise BenchError(f"固定局面の {number} 行目に id（文字列）がありません")
        features = row.get("features")
        if not isinstance(features, list) or len(set(map(repr, features))) != len(features):
            raise BenchError(f"固定局面の {number} 行目の features が配列でないか重複しています")
        for feature in features:
            if type(feature) is not int or not (0 <= feature < feature_count):
                raise BenchError(f"固定局面の {number} 行目の特徴番号が範囲外です: {feature}")
        if type(row.get("label")) is not int:
            raise BenchError(f"固定局面の {number} 行目の label が整数ではありません")
        if row["id"] in ids:
            raise BenchError(f"固定局面の id が重複しています: {row['id']}")
        ids.add(row["id"])
        positions.append(row)
    if not positions:
        raise BenchError("固定局面が 1 件もありません")
    return positions


# {
#   "責務": {"benchmark": "固定局面で評価値を求め、誤差・符号一致率・出力ハッシュを集計する"},
#   "処理": ["各局面で整数の評価値を求める", "評価値を qa で割って cp にし、label との誤差を集計する", "|label| が min_abs 以上の局面で符号一致率を求める", "評価値の列の sha256 を求める"],
#   "引数": {"network_path": "重みファイル", "positions": "load_positions の結果", "min_abs": "符号一致率の対象にする |label| の下限（cp、1 以上。既定値は作らない）"},
#   "戻り値": {"report": "集計の辞書（format・件数・誤差・符号一致率・出力ハッシュ）"},
#   "エラー": {"BenchError": "min_abs が 1 未満、または符号一致率の対象が無いとき", "NnueError": "重みの読込に失敗したとき"}
# }
def benchmark(network_path: Path, positions: list[dict], min_abs: int) -> dict:
    if min_abs < 1:
        raise BenchError("min_abs は 1 以上の整数です")
    network = load_network(network_path)
    scores: list[int] = []
    errors: list[float] = []
    matches = 0
    judged = 0
    for position in positions:
        score = network.evaluate_features(position["features"])
        scores.append(score)
        cp = score / network.qa
        label = position["label"]
        errors.append(abs(cp - label))
        if abs(label) >= min_abs:
            judged += 1
            if (cp > 0) == (label > 0) and cp != 0 and label != 0:
                matches += 1
    if judged == 0:
        raise BenchError(f"|label| が {min_abs} 以上の局面がありません")
    digest = hashlib.sha256(json.dumps(scores).encode("utf-8")).hexdigest()
    return {
        "format": BENCH_FORMAT,
        "positions": len(positions),
        "mean_abs_error_cp": sum(errors) / len(errors),
        "max_abs_error_cp": max(errors),
        "sign_match_rate": matches / judged,
        "sign_judged": judged,
        "min_abs_cp": min_abs,
        "output_sha256": digest,
    }


# {
#   "責務": {"main": "固定局面ベンチマークの CLI を実行し、報告を表示または書く"},
#   "処理": ["引数を読む", "局面を読んで benchmark を実行する", "--out があれば新規ファイルへ書き、なければ標準出力へ表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、入力の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの固定局面ベンチマーク")
    parser.add_argument("--network", required=True, type=Path)
    parser.add_argument("--positions", required=True, type=Path)
    parser.add_argument("--feature-count", required=True, type=int, help="入力特徴の総数（重みファイルと一致させる）")
    parser.add_argument("--min-abs", required=True, type=int, help="符号一致率の対象にする |label| の下限（cp、既定値は作らない）")
    parser.add_argument("--out", type=Path, default=None, help="報告の出力先（既存ファイルは上書きしません）")
    args = parser.parse_args(argv)
    try:
        positions = load_positions(args.positions, args.feature_count)
        report = benchmark(args.network, positions, args.min_abs)
        text = json.dumps(report, ensure_ascii=False, indent=2)
        if args.out is not None:
            if args.out.exists():
                raise BenchError(f"出力先が既に存在します（上書きしません）: {args.out}")
            args.out.write_text(text + "\n", encoding="utf-8")
        else:
            print(text)
    except (BenchError, NnueError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
