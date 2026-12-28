#!/usr/bin/env python3
"""学習前後の評価ファイルを、同一条件の usi_match 設定 2 つに変換する CLI。対局そのものは起動しない。

2 つの設定は、学習側エンジン（engines.a）の EvalDir だけが異なり、対局条件（match）と相手（engines.b）は同一です。
出力された before.json と after.json は、そのまま usi_match の --config に渡せます。
"""

from __future__ import annotations

import argparse
import copy
import json
import sys
from pathlib import Path

# 出力ファイル名。学習前後の区別に使い、既存のファイルは上書きしない。
BEFORE_NAME = "before.json"
AFTER_NAME = "after.json"
# 学習側エンジンのキー。評価ファイルは options の EvalDir で指定する。
LEARNER_KEY = "a"
OPPONENT_KEY = "b"
EVAL_KEY = "EvalDir"


# {
#   "責務": {"MatchPairError": "学習前後の設定の作成に使う入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"MatchPairError": "設定の形式が不正、学習前後の評価先が同じ、または出力が既に存在するとき送出される"}
# }
class MatchPairError(ValueError):
    pass


# {
#   "責務": {"check_base": "基になる usi_match 設定に、学習側と相手と対局条件があるか検査する"},
#   "処理": ["engines・match がオブジェクトか検査する", "学習側と相手のエンジンに options があるか検査する", "学習側の options に EvalDir があるか検査する"],
#   "引数": {"base": "基になる usi_match 設定（辞書）"},
#   "戻り値": {},
#   "副作用": {},
#   "エラー": {"MatchPairError": "必要な項目が欠けている、または形式が違うとき"}
# }
def check_base(base: object) -> None:
    if not isinstance(base, dict):
        raise MatchPairError("基になる設定がオブジェクトではありません")
    engines = base.get("engines")
    if not isinstance(engines, dict):
        raise MatchPairError("設定に engines がありません")
    for key in (LEARNER_KEY, OPPONENT_KEY):
        engine = engines.get(key)
        if not isinstance(engine, dict) or not isinstance(engine.get("options"), dict):
            raise MatchPairError(f"engines.{key} に options がありません")
    if EVAL_KEY not in engines[LEARNER_KEY]["options"]:
        raise MatchPairError(f"engines.{LEARNER_KEY}.options に {EVAL_KEY} がありません（学習前後の評価先を置く場所）")
    if not isinstance(base.get("match"), dict):
        raise MatchPairError("設定に match がありません")


# {
#   "責務": {"build_pair": "学習前後の評価先だけを変えた、同一条件の usi_match 設定 2 つを作る"},
#   "処理": ["基の設定を検査する", "評価先が非空の文字列で、互いに異なるか検査する", "基の設定を複製し、学習側の EvalDir だけを差し替える", "match と相手が一致することを確かめる"],
#   "引数": {"base": "基になる usi_match 設定（辞書）", "before_eval_dir": "学習前の評価ファイルの場所", "after_eval_dir": "学習後の評価ファイルの場所"},
#   "戻り値": {"pair": "before と after の設定（辞書の組）"},
#   "副作用": {},
#   "エラー": {"MatchPairError": "基の設定が不正、評価先が空・同じ、または対局条件が一致しないとき"}
# }
def build_pair(base: dict, before_eval_dir: str, after_eval_dir: str) -> tuple[dict, dict]:
    check_base(base)
    for label, value in (("学習前", before_eval_dir), ("学習後", after_eval_dir)):
        if not isinstance(value, str) or not value.strip():
            raise MatchPairError(f"{label}の評価先は非空の文字列にしてください")
    if before_eval_dir == after_eval_dir:
        raise MatchPairError("学習前と学習後の評価先が同じです。学習の前後の比較になりません")

    pair = []
    for eval_dir in (before_eval_dir, after_eval_dir):
        config = copy.deepcopy(base)
        config["engines"][LEARNER_KEY]["options"][EVAL_KEY] = eval_dir
        pair.append(config)
    before, after = pair
    if before["match"] != after["match"] or before["engines"][OPPONENT_KEY] != after["engines"][OPPONENT_KEY]:
        raise MatchPairError("学習前後の対局条件または相手が一致しません")
    return before, after


# {
#   "責務": {"write_pair": "作った 2 つの設定を out-dir に before.json と after.json として書く"},
#   "処理": ["出力先を作る", "既存の出力があれば拒否する", "JSON として書く"],
#   "引数": {"out_dir": "出力先ディレクトリ", "pair": "before と after の設定（辞書の組）"},
#   "戻り値": {"paths": "書いたファイルの場所（before、after の順）"},
#   "副作用": {"ファイル": "out-dir に 2 つの JSON を書く"},
#   "エラー": {"MatchPairError": "出力ファイルが既に存在するとき", "OSError": "書き込みに失敗したとき"}
# }
def write_pair(out_dir: Path, pair: tuple[dict, dict]) -> list[Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    paths = [out_dir / BEFORE_NAME, out_dir / AFTER_NAME]
    for path in paths:
        if path.exists():
            raise MatchPairError(f"既に存在するため上書きしません: {path}")
    for path, config in zip(paths, pair):
        path.write_text(json.dumps(config, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return paths


# {
#   "責務": {"parse_args": "コマンドラインの引数を読む"},
#   "処理": ["基の設定・学習前後の評価先・出力先を定義する"],
#   "引数": {"argv": "コマンドラインの引数の配列"},
#   "戻り値": {"args": "読み取った引数の名前空間"},
#   "エラー": {"SystemExit": "必須引数の欠落のとき（argparse が終了コード 2 で終了する）"}
# }
def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="学習前後の評価先だけが違う、同一条件の usi_match 設定を 2 つ作ります。")
    parser.add_argument("--base", required=True, type=Path, metavar="config.json", help="基になる usi_match 設定（学習側 engines.a の options に EvalDir を置く）")
    parser.add_argument("--before-eval-dir", required=True, help="学習前の評価ファイルの場所")
    parser.add_argument("--after-eval-dir", required=True, help="学習後の評価ファイルの場所")
    parser.add_argument("--out-dir", required=True, type=Path, help="before.json と after.json の出力先")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "基の設定から学習前後の設定 2 つを作って書き出し、終了コードを返す"},
#   "処理": ["引数を読む", "基の設定を JSON として読む", "build_pair で作る", "write_pair で書き出す"],
#   "引数": {"argv": "コマンドラインの引数の配列（省略時は sys.argv[1:]）"},
#   "戻り値": {"exit_code": "成功 0、入力の不備 2"},
#   "副作用": {"ファイル": "out-dir に before.json と after.json を書く", "stderr": "失敗の理由を出す"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        base = json.loads(args.base.read_text(encoding="utf-8"))
        pair = build_pair(base, args.before_eval_dir, args.after_eval_dir)
        paths = write_pair(args.out_dir, pair)
    except (MatchPairError, OSError, json.JSONDecodeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 2
    print(json.dumps({"before": str(paths[0]), "after": str(paths[1])}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
