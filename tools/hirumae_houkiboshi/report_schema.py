"""真昼のほうき星（#308）の候補ごとの報告（info string hirumae_report の JSON）の形式を検査する。

賢者メリースライムの Risk-aware Expert が読む入力の仕様（doc/ai/HIRUMAE_HOUKIBOSHI_V1.md の 7 章）を、
検査の関数として定める。標準ライブラリだけを使う。
"""

from __future__ import annotations

import math
import re
from typing import Any

# 報告の形式の版（項目を変えたら上げる。C++ の candidate_report の format と一致させる）
REPORT_FORMAT = "risk-expert-report-v1"
# 探索の方式（C++ の kSearchRoot・kSearchAb2 と一致させる）
SEARCH_METHODS = ("root", "ab2")
# 方針の名前（forced は証明済みの勝ち・負けで決まった時）
POLICY_NAMES = ("ev", "safe", "upside", "forced")
# 証明結果の名前
PROVEN_NAMES = ("win", "loss", "none")
# 支持点の数（learner.SUPPORT_SIZE と一致させる）
SUPPORT_SIZE = 9
# USI の手（通常の手は 7g7f・2a2b+、打つ手は P*5e）
USI_MOVE = re.compile(r"^([1-9][a-i][1-9][a-i]\+?|[PLNSGBRK]\*[1-9][a-i])$")
# 数値の許容誤差（JSON の桁落ちを許す）
TOLERANCE = 1e-6


class ReportError(ValueError):
    """報告の形式が仕様に合わない時に送出される例外。"""


# {
#   "責務": {"_number": "有限の数であることを検査し、その値を返す"},
#   "処理": ["数（bool 以外）か調べる", "有限かを調べる", "範囲 low から high に入るかを調べる"],
#   "引数": {"value": "検査する値", "name": "項目名", "low": "下限", "high": "上限"},
#   "戻り値": {"number": "検査した数"},
#   "エラー": {"ReportError": "数でない、有限でない、範囲外の時に送出される"}
# }
def _number(value: Any, name: str, low: float, high: float) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ReportError(f"{name} は数である必要があります")
    if not math.isfinite(value):
        raise ReportError(f"{name} は有限の数である必要があります")
    if value < low - TOLERANCE or value > high + TOLERANCE:
        raise ReportError(f"{name} が範囲 [{low}, {high}] の外です: {value}")
    return float(value)


# {
#   "責務": {"validate_candidate": "候補 1 件の項目と値の範囲を検査する"},
#   "処理": ["手が USI の形式か調べる", "証明結果の名前を調べる", "危険度指標の範囲を調べる", "確率が 9 個で、非負・合計 1 かを調べる"],
#   "引数": {"entry": "候補 1 件の辞書"},
#   "戻り値": {"move": "検査した手の文字列"},
#   "エラー": {"ReportError": "項目が足りない、範囲外、形式違いの時に送出される"}
# }
def validate_candidate(entry: Any) -> str:
    if not isinstance(entry, dict):
        raise ReportError("候補は辞書である必要があります")
    move = entry.get("move")
    if not isinstance(move, str) or not USI_MOVE.match(move):
        raise ReportError(f"候補の手が USI の形式ではありません: {move!r}")
    if entry.get("proven") not in PROVEN_NAMES:
        raise ReportError(f"proven が不正です: {entry.get('proven')!r}")
    _number(entry.get("expected_value"), "expected_value", -1.0, 1.0)
    _number(entry.get("win_probability"), "win_probability", 0.0, 1.0)
    _number(entry.get("comeback_probability"), "comeback_probability", 0.0, 1.0)
    _number(entry.get("downside_probability"), "downside_probability", 0.0, 1.0)
    _number(entry.get("tail_risk"), "tail_risk", 0.0, 1.0)
    _number(entry.get("variance"), "variance", 0.0, 4.0)
    _number(entry.get("cvar"), "cvar", -1.0, 1.0)
    probs = entry.get("probs")
    if not isinstance(probs, list) or len(probs) != SUPPORT_SIZE:
        raise ReportError(f"probs は {SUPPORT_SIZE} 個の数である必要があります")
    values = [_number(p, "probs", 0.0, 1.0) for p in probs]
    if abs(sum(values) - 1.0) > 1e-6:
        raise ReportError(f"probs の合計は 1 である必要があります: {sum(values)}")
    return move


# {
#   "責務": {"validate_report": "候補ごとの報告 1 件（JSON の辞書）の形式を検査する"},
#   "処理": ["形式の版・探索の方式・方針・モデルの版を調べる", "候補を 1 件ずつ検査する", "選んだ手が候補の中にあるかを調べる"],
#   "引数": {"report": "報告の辞書（hirumae_report の JSON を読んだもの）"},
#   "戻り値": {"moves": "候補の手の列"},
#   "エラー": {"ReportError": "仕様に合わない時に送出される"}
# }
def validate_report(report: Any) -> list[str]:
    if not isinstance(report, dict):
        raise ReportError("報告は辞書である必要があります")
    if report.get("format") != REPORT_FORMAT:
        raise ReportError(f"format が {REPORT_FORMAT} ではありません")
    if report.get("search") not in SEARCH_METHODS:
        raise ReportError(f"search が不正です: {report.get('search')!r}")
    if report.get("policy") not in POLICY_NAMES:
        raise ReportError(f"policy が不正です: {report.get('policy')!r}")
    model_version = report.get("model_version")
    if not isinstance(model_version, str) or not model_version.strip():
        raise ReportError("model_version は空でない文字列である必要があります")
    _number(report.get("advantage"), "advantage", -1.0, 1.0)
    candidates = report.get("candidates")
    if not isinstance(candidates, list) or len(candidates) == 0:
        raise ReportError("candidates は 1 件以上の列である必要があります")
    moves = [validate_candidate(entry) for entry in candidates]
    if report.get("chosen") not in moves:
        raise ReportError("chosen が候補の中にありません")
    return moves
