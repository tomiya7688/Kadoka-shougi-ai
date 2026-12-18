#!/usr/bin/env python3
"""賢者メリースライムの Risk-aware Expert へ渡す報告を作る。

各候補手について、最善手だけでなく「どの手がどう危険か」を JSON で返す。
報告には、予測の版（model_version）と校正の版（calibration_version）を必ず含める。
"""

from __future__ import annotations

from typing import Any, Optional, Sequence

from distribution import DEFAULT_CVAR_ALPHA, risk_metrics
from risk_policy import GameContext, select_policy_name
from selector import Candidate, PROVEN_LOSS, PROVEN_WIN

# 報告の形式の版。項目を変えたら上げる。
REPORT_FORMAT_VERSION = "risk-expert-report-v1"


class ExpertReportError(ValueError):
    pass


# {
#   "責務": {"_check_version": "版の文字列が空でないか検査する"},
#   "処理": ["文字列で、空白を除いて 1 文字以上あるか調べる"],
#   "引数": {"name": "項目名", "value": "版の文字列"},
#   "エラー": {"ExpertReportError": "空・文字列以外のとき送出される"}
# }
def _check_version(name: str, value: Optional[str]) -> None:
    if not isinstance(value, str) or not value.strip():
        raise ExpertReportError(f"{name} は空でない文字列で指定してください")


# {
#   "責務": {"build_expert_report": "候補ごとの危険度指標と版を含む報告を作る"},
#   "処理": [
#     "版と候補と文脈を検査する",
#     "候補ごとに危険度指標を求め、証明結果を付ける",
#     "文脈から決まる方針の名前を添える",
#     "JSON に変換できる辞書にまとめる"
#   ],
#   "引数": {
#     "candidates": "候補の列",
#     "context": "局面の文脈",
#     "model_version": "予測モデルの版",
#     "calibration_version": "校正の版"
#   },
#   "戻り値": {"report": "報告の辞書（format・versions・selected_policy・moves を含む）"},
#   "エラー": {"ExpertReportError": "版が空、または候補が空のとき送出される"}
# }
def build_expert_report(
    candidates: Sequence[Candidate],
    context: GameContext,
    model_version: str,
    calibration_version: str,
) -> dict[str, Any]:
    _check_version("model_version", model_version)
    _check_version("calibration_version", calibration_version)
    if len(candidates) == 0:
        raise ExpertReportError("候補が空です")
    moves: list[dict[str, Any]] = []
    for candidate in candidates:
        metrics = risk_metrics(candidate.distribution, DEFAULT_CVAR_ALPHA)
        proven = candidate.proven
        entry: dict[str, Any] = {"move": candidate.move, "proven": proven}
        entry.update(metrics)
        entry["proven_win"] = proven == PROVEN_WIN
        entry["proven_loss"] = proven == PROVEN_LOSS
        moves.append(entry)
    return {
        "format": REPORT_FORMAT_VERSION,
        "versions": {"model_version": model_version, "calibration_version": calibration_version},
        "capability": {
            "perspective": "side_to_move",
            "value_range": [-1.0, 1.0],
            "outputs": ["distribution_metrics", "proof_result", "selected_policy"],
            "cancel_contract": "呼び出し側は選択の前に取消を確認し、取消時は SelectionCancelled 相当で止める",
            "uncertainty": "variance と entropy（分位点表現は entropy を持たない）",
        },
        "selected_policy": select_policy_name(context),
        "moves": moves,
    }
