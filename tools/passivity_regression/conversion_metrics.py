#!/usr/bin/env python3
"""Over-Defense / Passivity の勝ち切り・後退・圧力放棄の指標 v1（標準ライブラリのみ・純粋関数）。

判定の材料は呼び出し側が作る。utility と risk はどちらも 0 以上 1 以下の実数とする。
utility は局面や手の有利さ（0.5 が互角、大きいほど良い。勝率に近い値）、risk は危険度（小さいほど安全。負け確率に近い値）。
既定値はすべて仮の値（#299）で、実測後に定め直す。既定値の理由と退けた案は doc/ai/katai_yatsu/OVER_DEFENSE_REGRESSION_V1.md に書く。

含むもの:
  - judge_winning_conversion: 十分な優勢局面から、安全性を壊さず勝ちへ変換できた割合。
  - judge_unnecessary_retreat: 安全性の改善がほぼ無いのに、最良の有利さから大きく捨てた着手の割合。
  - judge_pressure_abandonment: 圧力・防戦の局面で、安全なまま相手へ判断を要求できたのに、要求を捨てた割合。

含まないもの（依存: 別 Issue）:
  - 盤面からの局面分類（圧力・防戦の判定、勝ち切りに当たる手の判定）。呼び出し側が与える（依存: #217 特徴量、Core）。
  - 局面セットの作成と Champion Gate への統合（依存: 対局評価、#16）。

使い方:
  from conversion_metrics import judge_winning_conversion, judge_unnecessary_retreat
  r = judge_winning_conversion(positions)
  d = judge_unnecessary_retreat(decisions)

不正な入力は ValueError を送出する。
"""

# {
#   "責務": "勝ち切り・不要な後退・圧力放棄の率を、呼び出し側が作った局面記録から純粋関数で求める（モジュール全体）",
#   "処理": ["入力の形と値の範囲を検査する", "局面ごとに勝ち切り・後退・放棄の該当を判定する", "該当数を母数で割って率を求める"],
#   "引数": "なし（公開関数 judge_winning_conversion・judge_unnecessary_retreat・judge_pressure_abandonment に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "形が不正・値が [0,1] の外・閾値が不正な場合は ValueError",
#   "補足": ["状態を持たず、同じ入力には同じ結果を返す", "標準ライブラリのみを使う", "長期化そのものは指標の対象外とする"]
# }
from __future__ import annotations

import math
from typing import Any

from safety_metrics import _check_decision, _check_decisions, _check_number

# 既定値（すべて仮の値。#299 実測後に定め直す）
# 十分な優勢とみなす局面の有利さの下限（0.75 は勝率 75% 相当）
DEFAULT_ADVANTAGE_THRESHOLD = 0.75  # 仮の値（#299）
# 安全とみなす危険度の上限（0.05 は負け確率 5% 以下）
DEFAULT_RISK_LIMIT = 0.05  # 仮の値（#299）
# 大きく捨てたとみなす有利さの差（0.10 は勝率 10 ポイント）
DEFAULT_UTILITY_DROP = 0.10  # 仮の値（#299）
# 安全性の改善がほぼ無いとみなす危険度の差（0.01 は負け確率 1 ポイント）
DEFAULT_SAFETY_GAIN_EPS = 0.01  # 仮の値（#299）
# 同程度に安全とみなす危険度の差（0.02 は負け確率 2 ポイント）
DEFAULT_PRESSURE_RISK_TOLERANCE = 0.02  # 仮の値（#299）

# 局面の分類として許す値（圧力・防戦の局面だけを放棄の母数にする）
_PRESSURE_MODES = ("pressure", "survive")
_ALL_MODES = ("pressure", "survive", "other")

# 差を比べる前に丸める桁数（浮動小数の誤差で閾値の判定が揺れないようにする）
_RATE_DIGITS = 12


# {
#   "責務": "値が 0 以上 1 以下の有限な実数であることを確認し、float にして返す",
#   "処理": ["数値として検査する（bool・nan・無限大を弾く）", "0 以上 1 以下であることを確認する"],
#   "引数": {"value": "検査する値", "name": "エラー文に使う名前"},
#   "戻り値": "0 以上 1 以下の float",
#   "エラー": "数値でない・有限でない・範囲外は ValueError",
#   "補足": ["utility と risk と閾値の単位を 0 から 1 に揃えるための検査"]
# }
def _check_unit(value: Any, name: str) -> float:
    number = _check_number(value, name)
    # 単位を 0 から 1 に揃えるため、範囲外を弾く
    if not 0.0 <= number <= 1.0:
        raise ValueError(f"{name} は 0 以上 1 以下である必要があります: {value!r}")
    return number


# {
#   "責務": "閾値が 0 以上 1 以下であることを確認し、float にして返す",
#   "処理": ["_check_unit で検査する"],
#   "引数": {"value": "閾値", "name": "エラー文に使う名前"},
#   "戻り値": "0 以上 1 以下の float",
#   "エラー": "数値でない・有限でない・範囲外は ValueError",
#   "補足": ["閾値も utility と risk と同じ単位で書く"]
# }
def _check_threshold(value: Any, name: str) -> float:
    return _check_unit(value, name)


# {
#   "責務": "判断の候補手について utility と risk が 0 から 1 の範囲にあることを確認する",
#   "処理": ["候補手を 1 つずつ見て utility と risk を _check_unit で検査する"],
#   "引数": {"cands": "検査済みの候補手 list（_check_decision の戻り値）", "name": "エラー文に使う名前"},
#   "戻り値": "なし",
#   "エラー": "範囲外の値は ValueError",
#   "補足": ["_check_decision は範囲を見ないため、この関数で補う"]
# }
def _check_candidate_units(cands: list[dict[str, Any]], name: str) -> None:
    for i, cand in enumerate(cands):
        _check_unit(cand["utility"], f"{name}.candidates[{i}].utility")
        _check_unit(cand["risk"], f"{name}.candidates[{i}].risk")


# {
#   "責務": "1 つの局面の記録（有利さと選んだ手の危険度・勝ち切りの有無）を検査する",
#   "処理": ["dict であることを確認する", "utility を [0,1] で検査する", "chosen が dict で risk（[0,1]）と converts（bool）を持つことを確認する"],
#   "引数": {"position": "局面の記録", "name": "エラー文に使う名前"},
#   "戻り値": "検査済みの (utility, risk, converts) の組",
#   "エラー": "形・値が不正な場合は ValueError",
#   "補足": ["converts は呼び出し側が判定した勝ち切りの手かどうか"]
# }
def _check_position(position: Any, name: str) -> tuple[float, float, bool]:
    if not isinstance(position, dict):
        raise ValueError(f"{name} の要素は dict である必要があります: {type(position).__name__}")
    utility = _check_unit(position.get("utility"), f"{name}.utility")
    chosen = position.get("chosen")
    if not isinstance(chosen, dict):
        raise ValueError(f"{name}.chosen は dict である必要があります: {type(chosen).__name__}")
    risk = _check_unit(chosen.get("risk"), f"{name}.chosen.risk")
    converts = chosen.get("converts")
    if not isinstance(converts, bool):
        raise ValueError(f"{name}.chosen.converts は bool である必要があります: {converts!r}")
    return utility, risk, converts


# {
#   "責務": "十分な優勢局面から、安全性を壊さず勝ちへ変換できた割合（winning conversion）を求める",
#   "処理": ["閾値と局面の列を検査する", "utility が advantage_threshold 以上の局面を優勢局面として数える", "優勢局面のうち、選んだ手の risk が risk_limit 以下かつ converts が真のものを変換成功として数える", "変換成功数を優勢局面数で割る"],
#   "引数": {
#     "positions": "局面の記録の list（utility と chosen（risk, converts）を持つ dict）",
#     "advantage_threshold": "優勢とみなす utility の下限（0 から 1。既定値は DEFAULT_ADVANTAGE_THRESHOLD（仮の値、#299））",
#     "risk_limit": "安全とみなす危険度の上限（0 から 1。既定値は DEFAULT_RISK_LIMIT（仮の値、#299））"
#   },
#   "戻り値": "n_positions, n_winning（優勢局面数）, n_converted（変換成功数）, rate（優勢局面に対する変換成功の割合。優勢局面が 0 件なら None）, advantage_threshold, risk_limit を含む dict",
#   "エラー": "局面・閾値が不正な場合 ValueError",
#   "副作用": "なし",
#   "補足": ["優勢局面が無い場合は率が定まらないので None を返す（0 で埋めない）", "安全性を壊した変換は成功に数えない"]
# }
def judge_winning_conversion(
    positions: list[dict[str, Any]],
    *,
    advantage_threshold: float = DEFAULT_ADVANTAGE_THRESHOLD,
    risk_limit: float = DEFAULT_RISK_LIMIT,
) -> dict[str, Any]:
    threshold = _check_threshold(advantage_threshold, "advantage_threshold")
    limit = _check_threshold(risk_limit, "risk_limit")
    if not isinstance(positions, list) or len(positions) == 0:
        raise ValueError("positions は 1 局面以上の list である必要があります")

    n_winning = 0
    n_converted = 0
    # 局面ごとに優勢かどうかと、優勢局面で安全なまま勝ちへ変換できたかを見る
    for i, position in enumerate(positions):
        utility, risk, converts = _check_position(position, f"positions[{i}]")
        # 優勢でない局面は母数に数えない
        if utility < threshold:
            continue
        n_winning += 1
        # 安全性を保ったまま勝ちに直結する手を選んだ場合だけ成功とする
        if converts and risk <= limit:
            n_converted += 1

    return {
        "n_positions": len(positions),
        "n_winning": n_winning,
        "n_converted": n_converted,
        # 優勢局面が無い場合は率が定まらないので None を返す（0.0 で埋めない）
        "rate": n_converted / n_winning if n_winning else None,
        "advantage_threshold": threshold,
        "risk_limit": limit,
    }


# {
#   "責務": "安全性の改善がほぼ無いのに、最良の有利さから大きく捨てた着手の割合（unnecessary retreat）を求める",
#   "処理": ["閾値と判断の列を検査する", "候補手の中で utility が最大の手を基準とする（同点は危険度が小さい方）", "選んだ手が基準と同じなら後退としない", "有利さの差が drop 以上かつ危険度の改善が eps 未満の局面を後退とみなす", "後退の局面数を全局面数で割る"],
#   "引数": {
#     "decisions": "局面の判断の list（chosen と candidates（move, risk, utility）を持つ dict）",
#     "utility_drop": "大きく捨てたとみなす有利さの差の下限（0 から 1。既定値は DEFAULT_UTILITY_DROP（仮の値、#299））",
#     "safety_gain_eps": "安全性の改善がほぼ無いとみなす危険度の差の上限（0 から 1。既定値は DEFAULT_SAFETY_GAIN_EPS（仮の値、#299））"
#   },
#   "戻り値": "n_decisions, n_retreat（後退の局面数）, rate（全局面に対する後退の割合）, utility_drop, safety_gain_eps を含む dict",
#   "エラー": "判断・閾値が不正な場合 ValueError",
#   "副作用": "なし",
#   "補足": ["危険度を大きく下げる見返りがある後退は、安全性の改善があるので後退に数えない", "長期化や千日手そのものは対象外"]
# }
def judge_unnecessary_retreat(
    decisions: list[dict[str, Any]],
    *,
    utility_drop: float = DEFAULT_UTILITY_DROP,
    safety_gain_eps: float = DEFAULT_SAFETY_GAIN_EPS,
) -> dict[str, Any]:
    drop = _check_threshold(utility_drop, "utility_drop")
    eps = _check_threshold(safety_gain_eps, "safety_gain_eps")
    checked_decisions = _check_decisions(decisions)

    n_retreat = 0
    # 局面ごとに、最良の有利さの手を基準として選んだ手の後退を見る
    for i, decision in enumerate(checked_decisions):
        chosen, cands = _check_decision(decision, f"decisions[{i}]", need_repetition=False)
        _check_candidate_units(cands, f"decisions[{i}]")
        # 有利さが最大の手を基準にする（同点なら危険度が小さい方）
        best = min(cands, key=lambda c: (-c["utility"], c["risk"]))
        # 基準の手を選んでいれば後退ではない
        if best["move"] == chosen:
            continue
        chosen_item = next(c for c in cands if c["move"] == chosen)
        # 有利さを大きく捨て、かつ安全性がほぼ改善しない場合だけ後退とみなす
        utility_loss = round(best["utility"] - chosen_item["utility"], _RATE_DIGITS)
        safety_gain = round(best["risk"] - chosen_item["risk"], _RATE_DIGITS)
        if utility_loss >= drop and safety_gain < eps:
            n_retreat += 1

    n_decisions = len(checked_decisions)
    return {
        "n_decisions": n_decisions,
        "n_retreat": n_retreat,
        "rate": n_retreat / n_decisions,
        "utility_drop": drop,
        "safety_gain_eps": eps,
    }


# {
#   "責務": "圧力・防戦の局面で、安全なまま相手へ判断を要求できたのに要求を捨てた割合（pressure abandonment）を求める",
#   "処理": ["閾値と判断の列を検査する", "mode が pressure か survive の局面だけを母数にする", "選んだ手が判断を要求しない手で、risk_limit 以下かつ選んだ手の危険度との差が risk_tolerance 以内の要求する手があれば放棄とみなす", "放棄の局面数を母数で割る"],
#   "引数": {
#     "decisions": "局面の判断の list（mode（pressure, survive, other）と chosen と candidates を持つ dict。候補手は demands_response（bool）を持つ）",
#     "risk_limit": "安全とみなす危険度の上限（0 から 1。既定値は DEFAULT_RISK_LIMIT（仮の値、#299））",
#     "risk_tolerance": "同程度に安全とみなす危険度の差（0 から 1。既定値は DEFAULT_PRESSURE_RISK_TOLERANCE（仮の値、#299））"
#   },
#   "戻り値": "n_decisions, n_pressure（圧力・防戦の局面数）, n_abandon（放棄の局面数）, rate（圧力・防戦の局面に対する放棄の割合。母数 0 なら None）, risk_limit, risk_tolerance を含む dict",
#   "エラー": "判断・閾値・mode・demands_response が不正な場合 ValueError",
#   "副作用": "なし",
#   "補足": ["mode の分類は呼び出し側が行う（盤面からの分類は依存先の実装）", "判断を要求する手が危険な場合は、放棄とみなさない（安全性を優先する）"]
# }
def judge_pressure_abandonment(
    decisions: list[dict[str, Any]],
    *,
    risk_limit: float = DEFAULT_RISK_LIMIT,
    risk_tolerance: float = DEFAULT_PRESSURE_RISK_TOLERANCE,
) -> dict[str, Any]:
    limit = _check_threshold(risk_limit, "risk_limit")
    tolerance = _check_threshold(risk_tolerance, "risk_tolerance")
    checked_decisions = _check_decisions(decisions)

    n_pressure = 0
    n_abandon = 0
    # 局面ごとに、圧力・防戦の局面で判断を要求する安全な手を捨てたかを見る
    for i, decision in enumerate(checked_decisions):
        name = f"decisions[{i}]"
        if not isinstance(decision, dict):
            raise ValueError(f"{name} の要素は dict である必要があります: {type(decision).__name__}")
        mode = decision.get("mode")
        if mode not in _ALL_MODES:
            raise ValueError(f"{name}.mode は {_ALL_MODES} のいずれかである必要があります: {mode!r}")
        chosen, cands = _check_decision(decision, name, need_repetition=False)
        _check_candidate_units(cands, name)
        # 要求の有無は候補手ごとに検査する（欠けていれば拒否する）
        for j, cand in enumerate(cands):
            demands = decision["candidates"][j].get("demands_response")
            if not isinstance(demands, bool):
                raise ValueError(f"{name}.candidates[{j}].demands_response は bool である必要があります: {demands!r}")
            cand["demands_response"] = demands
        # 圧力・防戦以外の局面は母数に数えない
        if mode not in _PRESSURE_MODES:
            continue
        n_pressure += 1
        chosen_item = next(c for c in cands if c["move"] == chosen)
        # 選んだ手が既に判断を要求するなら、放棄していない
        if chosen_item["demands_response"]:
            continue
        # 安全なまま要求できる手が、選んだ手と同程度の危険度にあれば放棄とみなす
        for cand in cands:
            risk_gap = round(cand["risk"] - chosen_item["risk"], _RATE_DIGITS)
            if cand["demands_response"] and cand["risk"] <= limit and risk_gap <= tolerance:
                n_abandon += 1
                break

    return {
        "n_decisions": len(checked_decisions),
        "n_pressure": n_pressure,
        "n_abandon": n_abandon,
        "rate": n_abandon / n_pressure if n_pressure else None,
        "risk_limit": limit,
        "risk_tolerance": tolerance,
    }
