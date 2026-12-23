#!/usr/bin/env python3
"""Over-Defense / Passivity 回帰の純粋判定 v1（標準ライブラリのみ）。

手ごとの役割（守りの手 "defense"、攻めの手 "attack"、その他 "other"）の列から、守りの手の割合と
攻めの手の割合を集計し、基準の列と比べて過剰防御・消極化の回帰を判定する。
役割を付ける判定基準（Core）と、対局の実行・学習への接続は含まない（未実装 / 依存: Core / 対局評価）。

使い方:
  from passivity_regression import summarize_roles, judge_over_defense_regression
  summary = summarize_roles(["defense", "attack", "other"])
  verdict = judge_over_defense_regression(current_moves, baseline_moves, threshold=0.10)

入力は手の役割を並べた list（例: ["defense", "attack", "other", ...]）。
閾値は呼び出し側が必ず指定する（既定値は置かない。値の決定は未実装 / 依存: 実測と Champion Gate 側の設計）。
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "手の役割の列から守り・攻めの割合を集計し、基準との差で過剰防御と消極化の回帰を判定する（モジュール全体）",
#   "処理": ["手の役割の列を検査する", "役割ごとの件数と割合を集計する", "基準との割合の差を閾値と比べる"],
#   "引数": "なし（公開関数 summarize_roles と judge_over_defense_regression に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "件数 0 の列や範囲外の役割、不正な閾値は ValueError",
#   "補足": ["標準ライブラリのみを使う", "defense_metrics（評価値の悪化量に基づく別指標）とは別の判定である"]
# }
from __future__ import annotations

import math
from typing import Any

ROLE_DEFENSE = "defense"
ROLE_ATTACK = "attack"
ROLE_OTHER = "other"
VALID_ROLES = (ROLE_DEFENSE, ROLE_ATTACK, ROLE_OTHER)

# 割合の差を比べる前に丸める桁数（浮動小数の誤差で閾値の判定が揺れないようにする）
_RATE_DIGITS = 12


# {
#   "責務": "手の役割の列を検査し、そのまま返す",
#   "処理": ["list であることを確認する", "件数が 1 以上であることを確認する", "各要素が VALID_ROLES のいずれかであることを確認する"],
#   "引数": {"moves": "手の役割の list", "name": "引数名（エラー文に使う）"},
#   "戻り値": "検査済みの手の役割 list",
#   "エラー": "list でない・件数 0・範囲外の役割は ValueError",
#   "補足": ["件数 0 の列は割合が定まらないため拒否する（既定値 0.0 で埋めない）"]
# }
def _check_moves(moves: Any, name: str) -> list[str]:
    # list であることを確認する
    if not isinstance(moves, list):
        raise ValueError(f"{name} は list である必要があります: {type(moves).__name__}")
    # 件数 0 は割合が定まらないので拒否する
    if len(moves) == 0:
        raise ValueError(f"{name} は 1 手以上必要です: 件数 0")
    # 各手の役割が範囲内であることを確認する
    for i, role in enumerate(moves):
        if not isinstance(role, str) or role not in VALID_ROLES:
            raise ValueError(f"{name}[{i}] は {VALID_ROLES} のいずれかです: {role!r}")
    return moves


# {
#   "責務": "しきい値が有限な 0 以上 1 以下の実数であることを確認する",
#   "処理": ["bool を除く int または float であることを確認する", "nan と無限大を弾く", "0 以上 1 以下であることを確認する"],
#   "引数": {"threshold": "割合の差のしきい値"},
#   "戻り値": "なし（不正な場合は例外を送出する）",
#   "エラー": "数値でない・有限でない・範囲外は ValueError",
#   "補足": ["割合は 0 から 1 の小数なので、しきい値も同じ単位で指定する"]
# }
def _check_threshold(threshold: Any) -> None:
    # bool は数値として扱わない
    if isinstance(threshold, bool) or not isinstance(threshold, (int, float)):
        raise ValueError(f"threshold は数値である必要があります: {threshold!r}")
    # nan と無限大を弾く
    if not math.isfinite(threshold):
        raise ValueError(f"threshold は有限な値である必要があります: {threshold!r}")
    # 割合の単位で 0 以上 1 以下に限る
    if threshold < 0 or threshold > 1:
        raise ValueError(f"threshold は 0 以上 1 以下である必要があります: {threshold!r}")


# {
#   "責務": "手の役割の列から、役割ごとの件数と守り・攻めの割合を求める",
#   "処理": ["列を検査する", "守り・攻め・その他の件数を数える", "件数を総手数で割って割合にする"],
#   "引数": {"moves": "手の役割の list（defense / attack / other）"},
#   "戻り値": "n_moves, defense_moves, attack_moves, other_moves, defense_rate, attack_rate を含む dict（割合は小数）",
#   "エラー": "列が不正な場合 ValueError",
#   "補足": ["総手数は列の長さで、役割の数の合計と一致する"]
# }
def summarize_roles(moves: list[str]) -> dict[str, Any]:
    # 列を検査する
    checked = _check_moves(moves, "moves")

    # 役割ごとの件数を数える
    n_moves = len(checked)
    defense_moves = sum(1 for role in checked if role == ROLE_DEFENSE)
    attack_moves = sum(1 for role in checked if role == ROLE_ATTACK)
    other_moves = n_moves - defense_moves - attack_moves

    return {
        "n_moves": n_moves,
        "defense_moves": defense_moves,
        "attack_moves": attack_moves,
        "other_moves": other_moves,
        "defense_rate": defense_moves / n_moves,
        "attack_rate": attack_moves / n_moves,
    }


# {
#   "責務": "現在の手の列を基準の列と比べ、過剰防御の回帰と消極化の回帰を判定する",
#   "処理": ["閾値を検査する", "両方の列を集計する", "守りの割合の増加が閾値を超えたら過剰防御の回帰とする",
#           "攻めの割合の減少が閾値を超えたら消極化の回帰とする", "どちらかで回帰なら regressed を true にする"],
#   "引数": {
#     "current_moves": "判定する側の手の役割 list",
#     "baseline_moves": "基準側の手の役割 list",
#     "threshold": "割合の差の許容幅（0 以上 1 以下。必ず呼び出し側が指定する。既定値なし）"
#   },
#   "戻り値": "current, baseline（summarize_roles の結果）、defense_rate_diff、attack_rate_drop、threshold、over_defense_regressed、passivity_regressed、regressed を含む dict",
#   "エラー": "列や閾値が不正な場合 ValueError",
#   "補足": ["差は current - baseline（守り）と baseline - current（攻め）で、正の値が悪化方向", "差が閾値ちょうどの場合は回帰としない"]
# }
def judge_over_defense_regression(
    current_moves: list[str],
    baseline_moves: list[str],
    *,
    threshold: float,
) -> dict[str, Any]:
    # 閾値を検査する（既定値は置かず、呼び出し側に必ず指定させる）
    _check_threshold(threshold)

    current = summarize_roles(current_moves)
    baseline = summarize_roles(baseline_moves)

    # 守りの割合が基準より閾値を超えて増えたかを見る（過剰防御）
    defense_diff = round(current["defense_rate"] - baseline["defense_rate"], _RATE_DIGITS)
    # 攻めの割合が基準より閾値を超えて減ったかを見る（消極化）
    attack_drop = round(baseline["attack_rate"] - current["attack_rate"], _RATE_DIGITS)

    over_defense = defense_diff > threshold
    passivity = attack_drop > threshold

    return {
        "current": current,
        "baseline": baseline,
        "defense_rate_diff": defense_diff,
        "attack_rate_drop": attack_drop,
        "threshold": threshold,
        "over_defense_regressed": over_defense,
        "passivity_regressed": passivity,
        "regressed": over_defense or passivity,
    }
