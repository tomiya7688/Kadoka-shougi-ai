#!/usr/bin/env python3
"""AI ごとの学習プロファイルの必須項目を検査する CLI。学習器は選ばず、未選定の AI は不備にする。"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path

import adoption_gate

# 終了コード。合格は 0、不備は 1、読み込み失敗は 2。
EXIT_OK = 0
EXIT_INVALID = 1
EXIT_READ_ERROR = 2
# 学習器が未選定であることを示す値。これは不備として扱う。
LEARNER_KIND_UNDECIDED = "undecided"


# {
#   "責務": {"ProfileError": "プロファイルの読み込みに失敗したことを、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ProfileError": "ファイルを読めない、JSON でない、またはオブジェクトでないとき送出される"}
# }
class ProfileError(Exception):
    pass


# {
#   "責務": {"is_nonempty_str": "値が前後の空白を除いても空でない文字列か判定する"},
#   "処理": ["文字列か判定する", "前後の空白を除いて空でないか見る"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"ok": "空でない文字列なら True"},
#   "エラー": {}
# }
def is_nonempty_str(value) -> bool:
    return isinstance(value, str) and value.strip() != ""


# {
#   "責務": {"is_finite_number": "値が有限の数（bool は除く）か判定する"},
#   "処理": ["int または float か判定する（bool は数として扱わない）", "nan・inf でないか見る"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"ok": "有限の数なら True"},
#   "エラー": {}
# }
def is_finite_number(value) -> bool:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(value)


# {
#   "責務": {"is_positive_int": "値が 1 以上の整数（bool は除く）か判定する"},
#   "処理": ["int か判定する（bool は整数として扱わない）", "1 以上か見る"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"ok": "1 以上の整数なら True"},
#   "エラー": {}
# }
def is_positive_int(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and value >= 1


# {
#   "責務": {"validate_profile": "学習プロファイルの必須項目を検査し、不備の理由を日本語で一覧にする"},
#   "処理": ["オブジェクトか検査する", "ai_id と purpose を検査する", "target_metric が adoption_gate.METRICS にあるか検査する", "comparison を検査する", "adoption を検査し、metric が target_metric と同じか見る", "data を検査する", "learner.kind が空または undecided でないか検査する", "未知の追加キーは無視する"],
#   "引数": {"profile": "JSON から読んだ学習プロファイルの辞書"},
#   "戻り値": {"reasons": "不備の理由の一覧（空なら合格）"},
#   "エラー": {}
# }
def validate_profile(profile) -> list[str]:
    if not isinstance(profile, dict):
        return ["プロファイルがオブジェクトではありません"]
    reasons: list[str] = []

    for key in ("ai_id", "purpose"):
        if not is_nonempty_str(profile.get(key)):
            reasons.append(f"{key} が空でない文字列ではありません")

    # 目的指標は既定値を作らず、採用判定と同じ指標名だけを認める。
    target = profile.get("target_metric")
    if not is_nonempty_str(target):
        reasons.append("target_metric が空でない文字列ではありません")
        target = None
    elif target not in adoption_gate.METRICS:
        reasons.append(f"target_metric が未知の指標です: {target}")

    comparison = profile.get("comparison")
    if not isinstance(comparison, dict):
        reasons.append("comparison がオブジェクトではありません")
    else:
        opponents = comparison.get("opponents")
        if not isinstance(opponents, list) or len(opponents) == 0:
            reasons.append("comparison.opponents が空でないリストではありません")
        if not is_nonempty_str(comparison.get("conditions")):
            reasons.append("comparison.conditions が空でない文字列ではありません")

    adoption = profile.get("adoption")
    if not isinstance(adoption, dict):
        reasons.append("adoption がオブジェクトではありません")
    else:
        metric = adoption.get("metric")
        if not is_nonempty_str(metric):
            reasons.append("adoption.metric が空でない文字列ではありません")
        elif target is not None and metric != target:
            reasons.append(
                f"adoption.metric が target_metric と一致しません: {metric} と {target}"
            )
        min_gain = adoption.get("min_gain")
        if not is_finite_number(min_gain) or min_gain < 0:
            reasons.append("adoption.min_gain が 0 以上の数ではありません")
        if not is_positive_int(adoption.get("min_games")):
            reasons.append("adoption.min_games が 1 以上の整数ではありません")

    data = profile.get("data")
    if not isinstance(data, dict):
        reasons.append("data がオブジェクトではありません")
    else:
        if not is_nonempty_str(data.get("source")):
            reasons.append("data.source が空でない文字列ではありません")
        if not is_nonempty_str(data.get("holdout")):
            reasons.append("data.holdout が空でない文字列ではありません")

    learner = profile.get("learner")
    if not isinstance(learner, dict):
        reasons.append("learner がオブジェクトではありません")
    else:
        kind = learner.get("kind")
        if not is_nonempty_str(kind):
            reasons.append(
                "learner.kind が空でない文字列ではありません（学習器が未選定の AI は学習対象にできません）"
            )
        elif kind.strip() == LEARNER_KIND_UNDECIDED:
            reasons.append(
                "learner.kind が undecided です（学習器が未選定のため、学習対象にできません）"
            )

    return reasons


# {
#   "責務": {"load_profile": "学習プロファイルの JSON ファイルを読み、オブジェクトとして返す"},
#   "処理": ["ファイルを JSON として読む", "オブジェクトか検査する"],
#   "引数": {"path": "学習プロファイルの JSON ファイルのパス"},
#   "戻り値": {"profile": "JSON から読んだ辞書"},
#   "エラー": {"ProfileError": "ファイルを読めない、JSON でない、またはオブジェクトでないとき"}
# }
def load_profile(path: Path) -> dict:
    try:
        with open(path, encoding="utf-8") as f:
            profile = json.load(f)
    except OSError as error:
        raise ProfileError(f"プロファイルを読めません: {path} ({error})") from error
    except ValueError as error:
        raise ProfileError(f"プロファイルが JSON ではありません: {path} ({error})") from error
    if not isinstance(profile, dict):
        raise ProfileError(f"プロファイルがオブジェクトではありません: {path}")
    return profile


# {
#   "責務": {"build_parser": "learning_profile の CLI 引数を定義する"},
#   "処理": ["必須の --profile 引数を定義する"],
#   "引数": {},
#   "戻り値": {"parser": "argparse.ArgumentParser"},
#   "エラー": {}
# }
def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="AI ごとの学習プロファイルの必須項目を検査します。学習器は選びません。"
    )
    parser.add_argument("--profile", required=True, type=Path, metavar="profile.json", help="検査する学習プロファイルの JSON ファイル")
    return parser


# {
#   "責務": {"main": "CLI を実行し、プロファイルの合否を終了コードと標準出力・標準エラーで示す"},
#   "処理": ["引数を解析する", "プロファイルを読む（失敗は終了コード2）", "validate_profile で検査する", "合格なら OK を標準出力へ出し0を返す", "不備の理由を標準エラーへ出し1を返す"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（合格=0、不備=1、読み込み失敗=2）"},
#   "副作用": {"標準出力": "合格時に OK を出す", "標準エラー": "読み込み失敗や不備の理由を出す"},
#   "エラー": {"ProfileError": "読み込みに失敗したとき（終了コード2）"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        profile = load_profile(args.profile)
    except ProfileError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_READ_ERROR
    reasons = validate_profile(profile)
    if reasons:
        for reason in reasons:
            print(f"不備: {reason}", file=sys.stderr)
        return EXIT_INVALID
    print("OK")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
