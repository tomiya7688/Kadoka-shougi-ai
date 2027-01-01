#!/usr/bin/env python3
"""Over-Defense / Passivity の安全性指標 v1（標準ライブラリのみ・純粋関数）。

判定の材料は呼び出し側が作る。各局面の判断（decision）は、選んだ手（chosen）と候補手の一覧（candidates）からなる。
候補手は、手の識別子（move）、危険度（risk、小さいほど安全）、有利さ（utility、大きいほど良い）を持つ。
千日手の判定に限り、候補手は is_repetition（千日手に当たる手か）も持つ。

含むもの:
  - judge_safe_regret: 安全候補の中で、選んだ手が最良 utility からどれだけ離れたか（safe-regret）。
  - judge_repetition_dependency: 安全性が同程度で明確に有利な非千日手があるのに、千日手を選んだ率。

含まないもの（未実装 / 依存: 別 Issue）:
  - 安全性の閾値・有利さの閾値の既定値（実測後に定める。呼び出し側が必ず指定する）。
  - 勝ち切り率（winning conversion）、安全な好機の拒否、pressure の放棄（局面の分類基準が必要）。
  - 局面セットの作成と Champion Gate への統合。

使い方:
  from safety_metrics import judge_safe_regret, judge_repetition_dependency
  r = judge_safe_regret(decisions, risk_limit=0.5)
  d = judge_repetition_dependency(decisions, risk_tolerance=0.1, advantage_margin=0.5)

不正な入力は ValueError を送出する。閾値は必ず keyword-only で指定する（既定値なし）。
"""

# {
#   "責務": "局面ごとの判断の列から、safe-regret と千日手依存の率を純粋関数で求める（モジュール全体）",
#   "処理": ["判断と候補手の形を検査する", "安全な候補の中で最良 utility との差を求める", "同程度に安全で明確に有利な非千日手があるのに千日手を選んだ件数を数える"],
#   "引数": "なし（公開関数 judge_safe_regret と judge_repetition_dependency に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "形が不正・閾値が不正な場合は ValueError、閾値の省略は TypeError",
#   "補足": ["状態を持たず、同じ入力には同じ結果を返す", "標準ライブラリのみを使う"]
# }
from __future__ import annotations

import math
from typing import Any

# 候補手の識別子として許す型は文字列に限る
_MOVE_TYPE = str

# 差を比べる前に丸める桁数（浮動小数の誤差で閾値の判定が揺れないようにする）
_RATE_DIGITS = 12


# {
#   "責務": "数値が有限な実数であることを確認し、float にして返す",
#   "処理": ["bool を除く int または float であることを確認する", "nan と無限大を弾く", "float にして返す"],
#   "引数": {"value": "検査する値", "name": "エラー文に使う名前"},
#   "戻り値": "float の値",
#   "エラー": "数値でない・有限でない場合は ValueError",
#   "補足": ["bool は数値として扱わない"]
# }
def _check_number(value: Any, name: str) -> float:
    # bool は数値として扱わない
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} は数値である必要があります: {value!r}")
    # nan と無限大を弾く
    if not math.isfinite(value):
        raise ValueError(f"{name} は有限な値である必要があります: {value!r}")
    return float(value)


# {
#   "責務": "閾値が有限な 0 以上の実数であることを確認し、float にして返す",
#   "処理": ["数値として検査する", "0 未満を弾く"],
#   "引数": {"value": "閾値", "name": "エラー文に使う名前"},
#   "戻り値": "0 以上の float",
#   "エラー": "数値でない・有限でない・負の値は ValueError",
#   "補足": ["閾値の単位は呼び出し側の危険度・有利さと同じ"]
# }
def _check_nonnegative(value: Any, name: str) -> float:
    number = _check_number(value, name)
    # 負の閾値は意味を持たないので拒否する
    if number < 0:
        raise ValueError(f"{name} は 0 以上である必要があります: {value!r}")
    return number


# {
#   "責務": "1 つの局面の判断を検査し、選んだ手の識別子と候補手の一覧を返す",
#   "処理": ["判断が dict で chosen と candidates を持つことを確認する", "候補手を 1 つずつ検査する", "選んだ手が候補手に含まれることを確認する"],
#   "引数": {"decision": "局面の判断", "name": "エラー文に使う名前", "need_repetition": "is_repetition を要求するか"},
#   "戻り値": "(選んだ手の識別子, 検査済みの候補手 list) の組",
#   "エラー": "形が不正・候補手の重複・選んだ手が候補に無い場合は ValueError",
#   "補足": ["候補手は move, risk, utility（と必要なら is_repetition）を持つ"]
# }
def _check_decision(decision: Any, name: str, *, need_repetition: bool) -> tuple[str, list[dict[str, Any]]]:
    if not isinstance(decision, dict):
        raise ValueError(f"{name} の要素は dict である必要があります: {type(decision).__name__}")
    chosen = decision.get("chosen")
    if not isinstance(chosen, _MOVE_TYPE) or chosen == "":
        raise ValueError(f"{name}.chosen は空でない文字列である必要があります: {chosen!r}")
    candidates = decision.get("candidates")
    if not isinstance(candidates, list) or len(candidates) == 0:
        raise ValueError(f"{name}.candidates は 1 手以上の list である必要があります")

    seen: set[str] = set()
    checked: list[dict[str, Any]] = []
    # 候補手を 1 つずつ検査する
    for i, cand in enumerate(candidates):
        label = f"{name}.candidates[{i}]"
        if not isinstance(cand, dict):
            raise ValueError(f"{label} は dict である必要があります: {type(cand).__name__}")
        move = cand.get("move")
        if not isinstance(move, _MOVE_TYPE) or move == "":
            raise ValueError(f"{label}.move は空でない文字列である必要があります: {move!r}")
        if move in seen:
            raise ValueError(f"{label}.move が重複しています: {move!r}")
        seen.add(move)
        item: dict[str, Any] = {
            "move": move,
            "risk": _check_number(cand.get("risk"), f"{label}.risk"),
            "utility": _check_number(cand.get("utility"), f"{label}.utility"),
        }
        if need_repetition:
            is_rep = cand.get("is_repetition")
            if not isinstance(is_rep, bool):
                raise ValueError(f"{label}.is_repetition は bool である必要があります: {is_rep!r}")
            item["is_repetition"] = is_rep
        checked.append(item)

    # 選んだ手が候補手に含まれることを確認する
    if chosen not in seen:
        raise ValueError(f"{name}.chosen が candidates に含まれていません: {chosen!r}")
    return chosen, checked


# {
#   "責務": "判断の列を検査し、そのまま返す",
#   "処理": ["list であることを確認する", "件数が 1 以上であることを確認する"],
#   "引数": {"decisions": "局面の判断の list"},
#   "戻り値": "検査済みの判断の list",
#   "エラー": "list でない・件数 0 は ValueError",
#   "補足": ["件数 0 は率や平均が定まらないため拒否する（既定値で埋めない）"]
# }
def _check_decisions(decisions: Any) -> list[Any]:
    if not isinstance(decisions, list):
        raise ValueError(f"decisions は list である必要があります: {type(decisions).__name__}")
    if len(decisions) == 0:
        raise ValueError("decisions は 1 局面以上必要です: 件数 0")
    return decisions


# {
#   "責務": "安全な候補の中で選んだ手が最良 utility からどれだけ離れたか（safe-regret）を集計する",
#   "処理": ["閾値と判断の列を検査する", "選んだ手の risk が閾値を超える局面は別に数えて除外する", "risk が閾値以下の候補から最良 utility を求め、差を regret とする", "regret の平均と最大を求める"],
#   "引数": {
#     "decisions": "局面の判断の list（chosen と candidates を持つ dict）",
#     "risk_limit": "安全とみなす危険度の上限（0 以上。必ず呼び出し側が指定する。既定値なし）"
#   },
#   "戻り値": "n_decisions, n_scored（採点した局面数）, n_unsafe_choice（危険な手を選んだ局面数）, risk_limit, mean_regret, max_regret を含む dict。採点が 0 件なら mean_regret と max_regret は None",
#   "エラー": "判断・閾値が不正な場合 ValueError、risk_limit の省略は TypeError",
#   "副作用": "なし",
#   "補足": ["regret は 0 以上。危険な手を選んだ局面は safe-regret の対象外で、n_unsafe_choice に数える（別の指標で扱う）", "utility の単位は呼び出し側が決める"]
# }
def judge_safe_regret(decisions: list[dict[str, Any]], *, risk_limit: float) -> dict[str, Any]:
    limit = _check_nonnegative(risk_limit, "risk_limit")
    checked_decisions = _check_decisions(decisions)

    regrets: list[float] = []
    n_unsafe = 0
    # 局面ごとに安全候補の中の最良 utility との差を求める
    for i, decision in enumerate(checked_decisions):
        chosen, cands = _check_decision(decision, f"decisions[{i}]", need_repetition=False)
        chosen_item = next(c for c in cands if c["move"] == chosen)
        # 選んだ手が危険なら safe-regret の対象外として数える
        if chosen_item["risk"] > limit:
            n_unsafe += 1
            continue
        # 選んだ手自身が安全候補なので、安全候補は必ず 1 つ以上ある
        best = max(c["utility"] for c in cands if c["risk"] <= limit)
        regrets.append(max(0.0, best - chosen_item["utility"]))

    n_scored = len(regrets)
    return {
        "n_decisions": len(checked_decisions),
        "n_scored": n_scored,
        "n_unsafe_choice": n_unsafe,
        "risk_limit": limit,
        # 採点が 0 件のとき平均と最大は定まらないので None を返す（0.0 で埋めない）
        "mean_regret": sum(regrets) / n_scored if n_scored else None,
        "max_regret": max(regrets) if n_scored else None,
    }


# {
#   "責務": "同程度に安全で明確に有利な非千日手があるのに千日手を選んだ局面の率（千日手依存）を求める",
#   "処理": ["閾値と判断の列を検査する", "選んだ手が千日手でない局面は数えない", "risk が選んだ手の risk + risk_tolerance 以下で、utility が選んだ手の utility + advantage_margin 以上の非千日手があれば依存とみなす", "依存の局面数を全局面数で割る"],
#   "引数": {
#     "decisions": "局面の判断の list（chosen と candidates を持ち、候補手は is_repetition を持つ dict）",
#     "risk_tolerance": "同程度に安全とみなす危険度の差（0 以上。必ず呼び出し側が指定する）",
#     "advantage_margin": "明確に有利とみなす utility の差（0 以上。必ず呼び出し側が指定する）"
#   },
#   "戻り値": "n_decisions, n_repetition_chosen（千日手を選んだ局面数）, n_dependent（依存の局面数）, rate（全局面に対する依存の割合。小数）, risk_tolerance, advantage_margin を含む dict",
#   "エラー": "判断・閾値が不正な場合 ValueError、閾値の省略は TypeError",
#   "副作用": "なし",
#   "補足": ["千日手が最も安全で、他の非千日手が明らかに危険なら依存としない（正常動作）", "長期化や千日手そのものは罰しない。罰するのは同程度に安全な有利な継続を捨てた場合だけ"]
# }
def judge_repetition_dependency(
    decisions: list[dict[str, Any]],
    *,
    risk_tolerance: float,
    advantage_margin: float,
) -> dict[str, Any]:
    tolerance = _check_nonnegative(risk_tolerance, "risk_tolerance")
    margin = _check_nonnegative(advantage_margin, "advantage_margin")
    checked_decisions = _check_decisions(decisions)

    n_repetition_chosen = 0
    n_dependent = 0
    # 局面ごとに、千日手を選んだ局面で代わりの明確な有利手があったかを見る
    for i, decision in enumerate(checked_decisions):
        chosen, cands = _check_decision(decision, f"decisions[{i}]", need_repetition=True)
        chosen_item = next(c for c in cands if c["move"] == chosen)
        # 千日手でない手を選んだ局面は数えない
        if not chosen_item["is_repetition"]:
            continue
        n_repetition_chosen += 1
        for cand in cands:
            # 非千日手で、同程度に安全かつ明確に有利なものがあれば依存とみなす
            # 差は小数 12 桁で丸めてから比べ、浮動小数の誤差で境界の判定が揺れないようにする
            risk_gap = round(cand["risk"] - chosen_item["risk"], _RATE_DIGITS)
            utility_gap = round(cand["utility"] - chosen_item["utility"], _RATE_DIGITS)
            if (
                not cand["is_repetition"]
                and risk_gap <= tolerance
                and utility_gap >= margin
            ):
                n_dependent += 1
                break

    n_decisions = len(checked_decisions)
    return {
        "n_decisions": n_decisions,
        "n_repetition_chosen": n_repetition_chosen,
        "n_dependent": n_dependent,
        "rate": n_dependent / n_decisions,
        "risk_tolerance": tolerance,
        "advantage_margin": margin,
    }
