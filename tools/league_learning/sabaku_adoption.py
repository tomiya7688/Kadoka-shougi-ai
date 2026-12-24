#!/usr/bin/env python3
"""砂漠のおてんば姫の学習前後の固定条件の評価と退行 gate から、更新を採用するか戻すかを決める純粋ロジック。対局や学習は起動しない。"""

from __future__ import annotations

from fractions import Fraction

from population_gate import (
    DECISION_PASS,
    DECISION_REJECT,
    DECISION_UNDETERMINED,
    PopulationGateError,
)

# 採用の判定結果。採用は adopt、戻すは reject、判定できないは undetermined とする。
DECISION_ADOPT = "adopt"
DECISION_REJECT_UPDATE = "reject"
DECISION_UNDETERMINED_UPDATE = "undetermined"

# 仮の値（#304）: 最悪相手層の勝率がこの幅以上に改善したときだけ採用する。実測後に主担当が見直す。
DEFAULT_MIN_GAIN = Fraction(1, 100)


# {
#   "責務": {"_is_int": "値が bool を除く整数かを判定する"},
#   "処理": ["bool を除外してから int か検査する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"is_int": "bool を除く整数なら True"},
#   "補足": ["bool は int の下位型なので、先に除外する"]
# }
def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"_check_benchmark": "build_benchmark の結果として、判定に必要な項目と候補 1 件だけを持つかを検査する"},
#   "処理": ["condition・min_games・robustness・matrix を持つか検査する", "robustness が候補 1 件だけか検査する"],
#   "引数": {"bench": "build_benchmark の戻り値", "label": "エラー文に使う before か after の名前"},
#   "戻り値": {"candidate": "唯一の候補名", "row": "その候補の相手層別の統計（matrix の該当行）"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "項目が無い、または候補が 1 件でないとき"},
#   "補足": ["候補が複数ある結果は、学習前後の 1 対 1 比較として扱えないため拒否する"]
# }
def _check_benchmark(bench: dict, label: str) -> tuple[str, dict]:
    if not isinstance(bench, dict) or any(
        key not in bench for key in ("condition", "min_games", "robustness", "matrix")
    ):
        raise PopulationGateError(f"{label} は build_benchmark の結果（condition・min_games・robustness・matrix）で指定してください")
    robustness = bench["robustness"]
    if not isinstance(robustness, dict) or len(robustness) != 1:
        raise PopulationGateError(f"{label} は候補を 1 件だけ持つ build_benchmark の結果で指定してください")
    candidate = next(iter(robustness))
    return candidate, bench["matrix"][candidate]


# {
#   "責務": {"judge_sabaku_adoption": "学習前後の最悪相手層の勝率と退行 gate から、更新を採用・戻し・判定保留のいずれにするかを決める"},
#   "処理": ["min_gain が 0 以上 1 以下の有理数か検査する", "before と after の固定条件・最少局数が一致するか検査する", "相手層の組が before と after で一致するか検査する", "退行 gate が reject なら戻す（最優先）", "最悪相手層の勝率が判定できない、局数不足の相手層がある、または gate が undetermined なら判定保留にする", "最悪相手層の勝率の改善（after - before）が min_gain 以上なら採用、未満なら戻す", "全体の平均勝率は判定に使わない（勝率のみで設計変更を正当化しない）"],
#   "引数": {"min_gain": "最悪相手層の勝率に必要な改善の下限（0 以上 1 以下の有理数）", "before": "学習前の build_benchmark の結果（候補 1 件）", "after": "学習後の build_benchmark の結果（候補 1 件）", "gate": "judge_population_gate の戻り値"},
#   "戻り値": {"result": "decision（adopt・reject・undetermined）、reasons（判定理由の文の一覧）、worst_gain（最悪相手層の勝率の改善、判定できなければ None）、min_gain、gate_decision、condition、min_games、before_worst と after_worst（相手層名と勝率）"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "min_gain・before・after・gate が不正、固定条件または最少局数が一致しないとき"},
#   "補足": ["採用の入力に使う「未学習評価」の区別は、この関数では検査できない。呼び出し側が学習前の評価を before として渡す（#304）", "min_gain の既定値は仮の値（#304）で、実測後に見直す", "探索学習寄与などの指標は、定義が決まるまで判定に含めない（#304）"]
# }
def judge_sabaku_adoption(
    min_gain: Fraction,
    before: dict,
    after: dict,
    gate: dict,
) -> dict:
    if not isinstance(min_gain, (int, Fraction)) or isinstance(min_gain, bool):
        raise PopulationGateError("min_gain は有理数で指定してください")
    if min_gain < 0 or min_gain > 1:
        raise PopulationGateError("min_gain は 0 以上 1 以下で指定してください")
    if not isinstance(gate, dict) or gate.get("decision") not in (
        DECISION_PASS,
        DECISION_REJECT,
        DECISION_UNDETERMINED,
    ):
        raise PopulationGateError("gate は judge_population_gate の戻り値で指定してください")
    if not isinstance(before, dict) or not isinstance(after, dict):
        raise PopulationGateError("before と after は build_benchmark の結果で指定してください")
    if before.get("condition") != after.get("condition"):
        raise PopulationGateError("before と after の固定条件（condition）は一致している必要があります")
    if before.get("min_games") != after.get("min_games"):
        raise PopulationGateError("before と after の最少局数（min_games）は一致している必要があります")

    before_candidate, before_row = _check_benchmark(before, "before")
    after_candidate, after_row = _check_benchmark(after, "after")
    before_rob = before["robustness"][before_candidate]
    after_rob = after["robustness"][after_candidate]

    worst_gain = None
    if before_rob["worst_rate"] is not None and after_rob["worst_rate"] is not None:
        worst_gain = after_rob["worst_rate"] - before_rob["worst_rate"]

    reasons: list[str] = []
    undetermined_reasons: list[str] = []
    if worst_gain is None:
        undetermined_reasons.append("最悪相手層の勝率を判定できる相手層がありません")
    if set(before_row) != set(after_row):
        undetermined_reasons.append("相手層の組が before と after で一致していません")
    if before_rob["undetermined"] or after_rob["undetermined"]:
        names = sorted(set(before_rob["undetermined"]) | set(after_rob["undetermined"]))
        undetermined_reasons.append(f"局数不足の相手層があります: {', '.join(names)}")
    if gate["decision"] == DECISION_UNDETERMINED:
        undetermined_reasons.append("相手層別の退行 gate が undetermined です（局数不足）")

    if gate["decision"] == DECISION_REJECT:
        decision = DECISION_REJECT_UPDATE
        reasons.append(f"相手層別の退行 gate が reject です: {', '.join(gate['regressed'])}")
    elif undetermined_reasons:
        decision = DECISION_UNDETERMINED_UPDATE
        reasons.extend(undetermined_reasons)
    elif worst_gain >= min_gain:
        decision = DECISION_ADOPT
        reasons.append("最悪相手層の勝率が min_gain 以上に改善し、退行 gate も pass です")
    else:
        decision = DECISION_REJECT_UPDATE
        reasons.append("最悪相手層の勝率の改善が min_gain に届きません")

    return {
        "decision": decision,
        "reasons": reasons,
        "worst_gain": worst_gain,
        "min_gain": Fraction(min_gain),
        "gate_decision": gate["decision"],
        "condition": dict(before["condition"]),
        "min_games": before["min_games"],
        "before_worst": {"population": before_rob["worst_population"], "rate": before_rob["worst_rate"]},
        "after_worst": {"population": after_rob["worst_population"], "rate": after_rob["worst_rate"]},
    }
