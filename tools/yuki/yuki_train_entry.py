#!/usr/bin/env python3
"""雪の村の死神ユキムラの NNUE 学習の入口（Issue #305 完了条件「学習可能なNNUE系モデル」の入口）。設定と教師データを検査し、未学習の初期重みを作る。学習の実行本体は未実装（欠落リストに未実行と理由を書く）。"""

from __future__ import annotations

import argparse
import json
import random
import sys
from pathlib import Path

from yuki_nnue import Network, NnueError, save_network

TRAIN_FORMAT = "kadoka.yuki_train_config.v1"
# 教師候補は #305 本文「学習」の一覧に対応する。Teacher Committee などの実装は未実装のため、名前だけを受け付ける。
TEACHERS = ("search_result", "game_result", "teacher_committee", "old_checkpoint")
CONFIG_KEYS = ("format", "feature_count", "hidden_size", "qa", "init_seed", "init_range", "teacher", "data")
INT16_MAX = 32767
EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"TrainConfigError": "学習設定や教師データの不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"TrainConfigError": "設定の読込・検査、教師データの検査に失敗したとき送出される"}
# }
class TrainConfigError(Exception):
    pass


# {
#   "責務": {"_positive_int": "設定値が 1 以上の整数か検査する"},
#   "処理": ["bool を除く整数か検査する", "1 以上か検査する"],
#   "引数": {"config": "設定の辞書", "key": "項目名"},
#   "戻り値": {"value": "検査済みの整数"},
#   "エラー": {"TrainConfigError": "整数でない、または 1 未満のとき"}
# }
def _positive_int(config: dict, key: str) -> int:
    value = config[key]
    if type(value) is not int or value < 1:
        raise TrainConfigError(f"{key} は 1 以上の整数です")
    return value


# {
#   "責務": {"load_config": "学習設定の JSON を読み、項目を検査して、教師データの場所を解決する"},
#   "処理": ["JSON として読む", "項目の過不足と format を検査する", "各値の型と範囲を検査する", "data を設定ファイルのフォルダ基準で解決する"],
#   "引数": {"path": "設定ファイルのパス"},
#   "戻り値": {"config": "検査済みの設定の辞書（data は解決済みの Path）"},
#   "エラー": {"TrainConfigError": "読めない、JSON でない、項目が不正なとき"}
# }
def load_config(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            config = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise TrainConfigError(f"設定ファイルを読めません: {path} ({error})") from error
    if not isinstance(config, dict):
        raise TrainConfigError("設定ファイルがオブジェクトではありません")
    missing = [key for key in CONFIG_KEYS if key not in config]
    unknown = [key for key in config if key not in CONFIG_KEYS]
    if missing:
        raise TrainConfigError(f"設定に項目がありません: {', '.join(missing)}")
    if unknown:
        raise TrainConfigError(f"設定に未知の項目があります: {', '.join(unknown)}")
    if config["format"] != TRAIN_FORMAT:
        raise TrainConfigError(f"format は {TRAIN_FORMAT} です")
    _positive_int(config, "feature_count")
    _positive_int(config, "hidden_size")
    if type(config["qa"]) is not int or not (1 <= config["qa"] <= INT16_MAX):
        raise TrainConfigError("qa は 1〜32767 の整数です")
    if type(config["init_seed"]) is not int or config["init_seed"] < 0:
        raise TrainConfigError("init_seed は 0 以上の整数です")
    if type(config["init_range"]) is not int or not (1 <= config["init_range"] <= INT16_MAX):
        raise TrainConfigError("init_range は 1〜32767 の整数です")
    if config["teacher"] not in TEACHERS:
        raise TrainConfigError(f"teacher は {', '.join(TEACHERS)} のいずれかです")
    if not isinstance(config["data"], str) or not config["data"]:
        raise TrainConfigError("data は空でない文字列のパスです")
    resolved = dict(config)
    resolved["data"] = (path.parent / config["data"]).resolve()
    return resolved


# {
#   "責務": {"check_samples": "教師データ（1行1局面の JSONL）の形式を全行について検査する"},
#   "処理": ["各行を JSON として読む", "features が重複しない範囲内の整数の配列か検査する", "target が整数か検査する"],
#   "引数": {"path": "教師データのパス", "feature_count": "入力特徴の総数"},
#   "戻り値": {"count": "検査した局面の数"},
#   "エラー": {"TrainConfigError": "読めない、行の形式が不正、または特徴・target が不正なとき"}
# }
def check_samples(path: Path, feature_count: int) -> int:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as error:
        raise TrainConfigError(f"教師データを読めません: {path} ({error})") from error
    count = 0
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise TrainConfigError(f"教師データの {number} 行目が JSON ではありません") from error
        if not isinstance(row, dict) or "features" not in row or "target" not in row:
            raise TrainConfigError(f"教師データの {number} 行目に features・target がありません")
        features = row["features"]
        if not isinstance(features, list) or len(set(map(repr, features))) != len(features):
            raise TrainConfigError(f"教師データの {number} 行目の features が配列でないか重複しています")
        for feature in features:
            if type(feature) is not int or not (0 <= feature < feature_count):
                raise TrainConfigError(f"教師データの {number} 行目の特徴番号が範囲外です: {feature}")
        if type(row["target"]) is not int:
            raise TrainConfigError(f"教師データの {number} 行目の target が整数ではありません")
        count += 1
    return count


# {
#   "責務": {"init_network": "設定の seed から決まる未学習の初期重みを作る（同じ設定なら同じ重み）"},
#   "処理": ["random.Random に seed を渡す", "特徴の重みと出力重みを ±init_range の整数で作る", "バイアスは 0 にする"],
#   "引数": {"config": "検査済みの設定の辞書"},
#   "戻り値": {"network": "未学習の Network"},
#   "エラー": {"NnueError": "設定の値が Network の範囲に合わないとき"}
# }
def init_network(config: dict) -> Network:
    rng = random.Random(config["init_seed"])
    feature_count = config["feature_count"]
    hidden = config["hidden_size"]
    rng_range = config["init_range"]
    feature_weights = [
        [rng.randint(-rng_range, rng_range) for _ in range(hidden)] for _ in range(feature_count)
    ]
    output_weights = [rng.randint(-rng_range, rng_range) for _ in range(hidden)]
    return Network(
        feature_count=feature_count,
        hidden_size=hidden,
        qa=config["qa"],
        feature_weights=feature_weights,
        feature_bias=[0] * hidden,
        output_weights=output_weights,
        output_bias=0,
    )


# {
#   "責務": {"plan": "設定と教師データの件数から、学習の計画（パラメータ数など）を作る"},
#   "処理": ["Network と同じ式でパラメータ数を求める", "教師局面数と teacher を並べる"],
#   "引数": {"config": "検査済みの設定の辞書", "sample_count": "検査した局面数"},
#   "戻り値": {"plan": "計画の辞書（表示と記録用）"}
# }
def plan(config: dict, sample_count: int) -> dict:
    feature_count = config["feature_count"]
    hidden = config["hidden_size"]
    return {
        "teacher": config["teacher"],
        "feature_count": feature_count,
        "hidden_size": hidden,
        "parameter_count": feature_count * hidden + 2 * hidden + 1,
        "sample_count": sample_count,
        "training_run": "未実行（学習の実行本体は未実装。欠落リスト yuki.md を参照）",
    }


# {
#   "責務": {"main": "学習設定の検査（check）と未学習の初期重み作成（init）の CLI を実行する"},
#   "処理": ["引数を読む", "check は設定と教師データを検査し、計画を表示する", "init は初期重みを新規ファイルに書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、検査や入力の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの NNUE 学習の入口")
    sub = parser.add_subparsers(dest="command", required=True)
    check = sub.add_parser("check", help="学習設定と教師データを検査し、計画を表示する")
    check.add_argument("--config", required=True, type=Path)
    init = sub.add_parser("init", help="未学習の初期重みを新規ファイルに書く")
    init.add_argument("--config", required=True, type=Path)
    init.add_argument("--out", required=True, type=Path, help="出力先（既存ファイルは上書きしません）")
    args = parser.parse_args(argv)
    try:
        config = load_config(args.config)
        if args.command == "check":
            count = check_samples(config["data"], config["feature_count"])
            print(json.dumps(plan(config, count), ensure_ascii=False, indent=2))
        else:
            if args.out.exists():
                raise TrainConfigError(f"出力先が既に存在します（上書きしません）: {args.out}")
            save_network(init_network(config), args.out)
            print(f"初期重みを書きました: {args.out}")
    except (TrainConfigError, NnueError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
