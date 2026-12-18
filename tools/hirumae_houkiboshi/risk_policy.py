#!/usr/bin/env python3
"""局面の文脈（優勢・互角・劣勢、残り時間、不確実性）から、使うリスク方針を選ぶ。

方針は危険度指標（distribution.risk_metrics の辞書）への重み付き和で候補手を採点する。
方針の名前と重みは固定設定とし、学習で決める部分は本ファイルの範囲外とする。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Mapping

# 優勢とみなす現局面の期待値の下限（#308 で実測後に定める）。
ADVANTAGE_HIGH = 0.25  # 初期値。実測で決める（#308）
# 劣勢とみなす現局面の期待値の上限（#308 で実測後に定める）。
ADVANTAGE_LOW = -0.25  # 初期値。実測で決める（#308）
# この残り時間（ミリ秒）未満では分布の計算を省き、期待値方針に固定する（#308 で実測後に定める）。
SHORT_TIME_MS = 1000  # 初期値。実測で決める（#308）
# 目的の指定値のうち、期待値方針だけを使うもの。
OBJECTIVE_EV_ONLY = "ev_only"
OBJECTIVE_NONE = "none"
OBJECTIVES = (OBJECTIVE_NONE, OBJECTIVE_EV_ONLY)
# 局面の段階の指定値。
PHASES = ("opening", "middle", "endgame")
# 方針の名前。
POLICY_EV = "ev"
POLICY_SAFE = "safe"
POLICY_UPSIDE = "upside"


class RiskPolicyError(ValueError):
    pass


# {
#   "責務": {"GameContext": "着手選択時の局面の文脈を保持する"},
#   "処理": ["値の範囲と指定値を検査する"],
#   "フィールド": {
#     "advantage": "現局面の期待値（-1〜1。手番側から見た値）",
#     "phase": "段階（opening・middle・endgame のいずれか）",
#     "remaining_ms": "残り時間（ミリ秒、0 以上）",
#     "uncertainty": "不確実性（分散などの 0 以上の値）",
#     "objective": "目的（none・ev_only のいずれか）",
#     "terminal": "終局局面かどうか"
#   },
#   "副作用": "なし（不変オブジェクト）",
#   "エラー": {"RiskPolicyError": "値が範囲外・指定外のとき送出される"}
# }
@dataclass(frozen=True)
class GameContext:
    advantage: float
    phase: str
    remaining_ms: int
    uncertainty: float = 0.0
    objective: str = OBJECTIVE_NONE
    terminal: bool = False

    # {
    #   "責務": {"__post_init__": "文脈の値が仕様の範囲か検査する"},
    #   "処理": ["期待値が -1〜1 の有限な数か検査する", "段階・目的・証明結果が指定値か検査する", "時間と不確実性が 0 以上か検査する"],
    #   "エラー": {"RiskPolicyError": "範囲外・指定外のとき送出される"}
    # }
    def __post_init__(self) -> None:
        if not -1.0 <= self.advantage <= 1.0:
            raise RiskPolicyError("advantage は -1 以上 1 以下で指定してください")
        if self.phase not in PHASES:
            raise RiskPolicyError("phase は opening・middle・endgame のいずれかで指定してください")
        if self.remaining_ms < 0:
            raise RiskPolicyError("remaining_ms は 0 以上で指定してください")
        if self.uncertainty < 0.0:
            raise RiskPolicyError("uncertainty は 0 以上で指定してください")
        if self.objective not in OBJECTIVES:
            raise RiskPolicyError("objective は none・ev_only のいずれかで指定してください")


# {
#   "責務": {"RiskPolicy": "危険度指標の重み付き和で候補を採点する方針を表す"},
#   "処理": ["重みを不変の辞書として保持する"],
#   "フィールド": {
#     "name": "方針の名前",
#     "weights": "指標名から重みへの辞書（負の重みは「小さいほど良い」指標に使う）"
#   },
#   "副作用": "なし（不変オブジェクト）"
# }
@dataclass(frozen=True)
class RiskPolicy:
    name: str
    weights: Mapping[str, float] = field(default_factory=dict)


# 固定の方針。重みは #308 で実測後に定める（現時点の初期値）。
POLICIES: dict[str, RiskPolicy] = {
    # 期待値だけで採点する。通常の scalar value 相当の比較基準。
    POLICY_EV: RiskPolicy(POLICY_EV, {"expected_value": 1.0}),  # 重みは初期値。A/B で決める（#308）
    # 優勢時: 期待値に加えて下側の期待値（CVaR）を重視し、分散と下側確率を避ける。
    POLICY_SAFE: RiskPolicy(
        POLICY_SAFE,
        {"expected_value": 1.0, "cvar": 0.5, "variance": -0.1, "tail_risk": -0.2},  # 重みは初期値。A/B で決める（#308）
    ),
    # 劣勢時: 分散と負け局面からの戻り確率を取りにいく。
    POLICY_UPSIDE: RiskPolicy(
        POLICY_UPSIDE,
        {"expected_value": 1.0, "comeback_probability": 0.3, "variance": 0.1},  # 重みは初期値。A/B で決める（#308）
    ),
}


# {
#   "責務": {"select_policy_name": "文脈から使う方針の名前を決める"},
#   "処理": [
#     "目的が ev_only なら期待値方針にする",
#     "残り時間が SHORT_TIME_MS 未満なら期待値方針にする（計算量を抑える）",
#     "期待値が ADVANTAGE_HIGH 以上なら安全方針、ADVANTAGE_LOW 以下なら上振れ方針にする",
#     "それ以外は期待値方針にする"
#   ],
#   "引数": {"context": "局面の文脈"},
#   "戻り値": {"name": "方針の名前"}
# }
def select_policy_name(context: GameContext) -> str:
    if context.objective == OBJECTIVE_EV_ONLY:
        return POLICY_EV
    if context.remaining_ms < SHORT_TIME_MS:
        return POLICY_EV
    if context.advantage >= ADVANTAGE_HIGH:
        return POLICY_SAFE
    if context.advantage <= ADVANTAGE_LOW:
        return POLICY_UPSIDE
    return POLICY_EV


# {
#   "責務": {"get_policy": "名前から固定の方針を取り出す"},
#   "処理": ["POLICIES から名前で引く", "無ければエラーにする（既定の方針は作らない）"],
#   "引数": {"name": "方針の名前"},
#   "戻り値": {"policy": "RiskPolicy"},
#   "エラー": {"RiskPolicyError": "名前が未定義のとき送出される"}
# }
def get_policy(name: str) -> RiskPolicy:
    if name not in POLICIES:
        raise RiskPolicyError(f"未定義の方針です: {name}")
    return POLICIES[name]


# {
#   "責務": {"score_metrics": "方針の重みで危険度指標を合計し、候補の点数を返す"},
#   "処理": ["重みのある指標を順に取り出して重みを掛けて足す", "指標が無ければエラーにする"],
#   "引数": {"metrics": "指標名から値への辞書", "policy": "使う方針"},
#   "戻り値": {"score": "点数（大きいほど良い）"},
#   "エラー": {"RiskPolicyError": "方針の指標が辞書に無いとき送出される"}
# }
def score_metrics(metrics: Mapping[str, float | None], policy: RiskPolicy) -> float:
    score = 0.0
    for key, weight in policy.weights.items():
        if key not in metrics or metrics[key] is None:
            raise RiskPolicyError(f"指標が無いため採点できません: {key}")
        score += weight * float(metrics[key])
    return score
