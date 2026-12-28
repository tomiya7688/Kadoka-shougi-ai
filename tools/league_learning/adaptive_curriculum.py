"""次 batch のデータ源の配分を、弱点・対戦相手別の成績・不確かさ・忘却の信号から決める純粋関数群。学習は起動しない。Issue #263。

配分は固定比率にしない。信号から softmax で得た目標に、全源へ一様に配る無作為監査の質量と、
源ごとの最低被覆（minimum coverage）を先に確保する。残りだけを信号で動かすため、
一時的な弱点へ過適応しても、どの源も被覆とランダム監査の下限を下回らない。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Dict, List, Mapping, Optional, Sequence, Tuple

# 信号の名前。各源にこの 4 つを必ず与える（欠けは既定値で埋めず、例外にする）。
SIGNAL_NAMES = ("validation_weakness", "league_matchup", "uncertainty", "forgetting")
# 数値比較の許容誤差。
_TOLERANCE = 1e-9


# {
#   "責務": {"CurriculumError": "配分の入力や設定の不備を、呼び出し側へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CurriculumError": "設定・信号・前回配分の値が範囲外、または欠けているとき送出される"}
# }
class CurriculumError(ValueError):
    pass


# {
#   "責務": {"CurriculumConfig": "配分と停止の規則に使う設定値を保持する。既定値は持たず、呼び出し側が毎回与える"},
#   "フィールド": {
#     "weights": "信号ごとの重み（SIGNAL_NAMES の全キー。0 以上で、合計が 0 より大きい）",
#     "temperature": "softmax の温度（0 より大きい）。小さいほど弱点へ寄り、大きいほど一様に近づく",
#     "floor": "源ごとの最低被覆の割合（0 以上）",
#     "audit": "全源へ一様に配るランダム監査の質量（0 以上 1 以下）",
#     "smoothing": "前回配分から目標へ寄せる割合 β（0 超 1 以下）。1 なら即時に目標へ移る",
#     "patience": "改善が無い評価の連続回数の上限（1 以上）",
#     "min_delta": "改善とみなす固定ベンチマークの最小増分（0 以上）",
#     "max_batches": "学習 batch の総数の上限（1 以上）"
#   },
#   "副作用": {},
#   "エラー": {"CurriculumError": "いずれかの値が範囲外のとき送出される（__post_init__ で検査）"},
#   "補足": ["floor * 源数 + audit は 1 以下でなければならない（残りの質量が負にならないため）"]
# }
@dataclass(frozen=True)
class CurriculumConfig:
    weights: Mapping[str, float]
    temperature: float
    floor: float
    audit: float
    smoothing: float
    patience: int
    min_delta: float
    max_batches: int

    # {
    #   "責務": {"__post_init__": "設定値の範囲と重みの名前を検査する"},
    #   "処理": [
    #     "重みが SIGNAL_NAMES と過不足なく一致し、0 以上で合計が正であることを検査する",
    #     "温度・被覆・監査・β・停止の値が範囲内であることを検査する"
    #   ],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"CurriculumError": "範囲外の値があるとき送出される"}
    # }
    def __post_init__(self) -> None:
        if set(self.weights) != set(SIGNAL_NAMES):
            raise CurriculumError(f"weights は {SIGNAL_NAMES} の全キーが必要です")
        if any(not _finite(w) or w < 0 for w in self.weights.values()):
            raise CurriculumError("重みは 0 以上の有限値です")
        if sum(self.weights.values()) <= 0:
            raise CurriculumError("重みの合計は 0 より大きくします")
        if not _finite(self.temperature) or self.temperature <= 0:
            raise CurriculumError("temperature は 0 より大きい有限値です")
        if not _finite(self.floor) or self.floor < 0:
            raise CurriculumError("floor は 0 以上の有限値です")
        if not _finite(self.audit) or not 0.0 <= self.audit <= 1.0:
            raise CurriculumError("audit は 0 以上 1 以下です")
        if not _finite(self.smoothing) or not 0.0 < self.smoothing <= 1.0:
            raise CurriculumError("smoothing は 0 超 1 以下です")
        if self.patience < 1 or self.max_batches < 1:
            raise CurriculumError("patience と max_batches は 1 以上です")
        if not _finite(self.min_delta) or self.min_delta < 0:
            raise CurriculumError("min_delta は 0 以上の有限値です")


# {
#   "責務": {"_finite": "値が有限の実数かを返す（内部用）"},
#   "処理": ["bool を除く数値かつ NaN・無限大でないかを調べる"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"ok": "有限の実数なら True"}
# }
def _finite(value: object) -> bool:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(float(value))


# {
#   "責務": {"source_score": "1 つの源の信号を重み付き平均して 0 から 1 のスコアにする"},
#   "処理": [
#     "信号が SIGNAL_NAMES の全キーを持ち、値が 0 から 1 の有限値であることを検査する",
#     "重み付き平均を重みの合計で割る"
#   ],
#   "引数": {
#     "signals": "信号名から値（0 から 1）への対応",
#     "config": "重みを含む CurriculumConfig"
#   },
#   "戻り値": {"score": "0 以上 1 以下のスコア"},
#   "エラー": {"CurriculumError": "信号が欠けている、または範囲外のとき送出される"}
# }
def source_score(signals: Mapping[str, float], config: CurriculumConfig) -> float:
    if set(signals) != set(SIGNAL_NAMES):
        raise CurriculumError(f"信号は {SIGNAL_NAMES} の全キーが必要です")
    for name in SIGNAL_NAMES:
        value = signals[name]
        if not _finite(value) or not 0.0 <= float(value) <= 1.0:
            raise CurriculumError(f"信号 {name} は 0 から 1 の有限値です")
    total = sum(config.weights[name] for name in SIGNAL_NAMES)
    weighted = sum(config.weights[name] * float(signals[name]) for name in SIGNAL_NAMES)
    return weighted / total


# {
#   "責務": {"target_distribution": "今の信号から、次 batch の源の配分の目標を作る（平滑化の前）"},
#   "処理": [
#     "源ごとのスコアを温度付き softmax にかけ、信号で動かす部分の比率 q を得る",
#     "残りの質量 1 - audit - floor * N を q で配る",
#     "各源へ audit / N と floor を先に足す（どの源も下限を下回らない）"
#   ],
#   "引数": {
#     "scores": "源名からスコア（0 から 1）への対応",
#     "config": "温度・被覆・監査を含む CurriculumConfig"
#   },
#   "戻り値": {"target": "源名から目標の割合への対応（合計 1）"},
#   "補足": ["floor * N + audit = 1 のとき、残りの質量は 0 になり信号は効かない（設定の上限）"]
# }
def target_distribution(scores: Mapping[str, float], config: CurriculumConfig) -> Dict[str, float]:
    names = list(scores)
    n = len(names)
    if n == 0:
        raise CurriculumError("源が 1 つもありません")
    if config.floor * n + config.audit > 1.0 + _TOLERANCE:
        raise CurriculumError("floor * 源数 + audit は 1 以下にします")
    remainder = max(0.0, 1.0 - config.audit - config.floor * n)
    top = max(scores.values())
    exps = {k: math.exp((scores[k] - top) / config.temperature) for k in names}
    total = sum(exps.values())
    return {
        k: config.audit / n + config.floor + remainder * exps[k] / total
        for k in names
    }


# {
#   "責務": {"next_distribution": "信号から次 batch の源の配分を作り、前回から急に動かないよう平滑化する"},
#   "処理": [
#     "各源の信号からスコアを作る",
#     "目標の配分を作る（target_distribution）",
#     "前回配分が無ければ目標をそのまま返す",
#     "前回配分があれば (1 - β) * 前回 + β * 目標 で寄せる"
#   ],
#   "引数": {
#     "signals": "源名から信号（信号名から 0 から 1 の値）への対応",
#     "config": "CurriculumConfig",
#     "previous": "前回の配分（源名から割合）。無ければ None。各源が被覆の下限以上で合計 1 であること"
#   },
#   "戻り値": {"distribution": "源名から割合への対応（合計 1、各源が下限以上）"},
#   "副作用": {},
#   "エラー": {"CurriculumError": "信号・前回配分の源集合が一致しない、値が範囲外のとき送出される"},
#   "補足": ["前回配分も下限を満たす必要がある。凸結合なので下限と合計 1 が保たれる"]
# }
def next_distribution(
    signals: Mapping[str, Mapping[str, float]],
    config: CurriculumConfig,
    previous: Optional[Mapping[str, float]] = None,
) -> Dict[str, float]:
    scores = {name: source_score(sig, config) for name, sig in signals.items()}
    target = target_distribution(scores, config)
    if previous is None:
        return target
    if set(previous) != set(target):
        raise CurriculumError("前回配分の源の集合が今の源と一致しません")
    for name, value in previous.items():
        if not _finite(value) or float(value) < config.floor - _TOLERANCE:
            raise CurriculumError(f"前回配分 {name} は被覆の下限を下回ります")
    if abs(sum(previous.values()) - 1.0) > 1e-6:
        raise CurriculumError("前回配分の合計は 1 にします")
    beta = config.smoothing
    # 凸結合のため、各源は (1 - β) * floor + β * (audit / N + floor) >= floor を保つ。
    return {k: (1.0 - beta) * float(previous[k]) + beta * target[k] for k in target}


# {
#   "責務": {"batch_counts": "配分から batch の各源の行数を、合計が batch_size になるよう決める"},
#   "処理": [
#     "各源に floor(割合 * batch_size) を配る",
#     "余りは小数部の大きい順に 1 行ずつ配る（同点は源の並び順）"
#   ],
#   "引数": {
#     "distribution": "源名から割合への対応（合計 1）",
#     "batch_size": "batch の行数（1 以上）"
#   },
#   "戻り値": {"counts": "源名から行数への対応（合計が batch_size）"},
#   "エラー": {"CurriculumError": "batch_size が 1 未満、または割合の合計が 1 から外れるとき送出される"},
#   "補足": ["各源の行数は floor(下限 * batch_size) 以上になる（最大剰余法の性質）"]
# }
def batch_counts(distribution: Mapping[str, float], batch_size: int) -> Dict[str, int]:
    if batch_size < 1:
        raise CurriculumError("batch_size は 1 以上です")
    if abs(sum(distribution.values()) - 1.0) > 1e-6:
        raise CurriculumError("配分の合計は 1 にします")
    names = list(distribution)
    exact = {k: distribution[k] * batch_size for k in names}
    counts = {k: int(math.floor(exact[k])) for k in names}
    left = batch_size - sum(counts.values())
    order = sorted(range(len(names)), key=lambda i: (-(exact[names[i]] - counts[names[i]]), i))
    for i in order[:left]:
        counts[names[i]] += 1
    return counts


# {
#   "責務": {"should_stop": "固定ベンチマークの履歴と batch 数から、学習を止めるかと理由を返す"},
#   "処理": [
#     "batch 数が上限に達したら理由 max_batches で止める",
#     "直近 patience 回の評価のうち、その前の最良値を min_delta 以上超えるものが無ければ理由 no_improvement で止める",
#     "評価が patience 回に満たない間は続ける"
#   ],
#   "引数": {
#     "history": "固定ベンチマークの評価値の時系列（大きいほど良い）",
#     "batches_done": "これまでに学習した batch 数",
#     "config": "patience・min_delta・max_batches を含む CurriculumConfig"
#   },
#   "戻り値": {"reason": "止める理由（max_batches・no_improvement）。続けるなら None"},
#   "補足": ["停止判定は、配分を動かす検証信号とは別の固定ベンチマークで行う（同じ信号で止めると過適応を見逃すため）"]
# }
def should_stop(
    history: Sequence[float], batches_done: int, config: CurriculumConfig
) -> Optional[str]:
    if batches_done >= config.max_batches:
        return "max_batches"
    if len(history) < config.patience + 1:
        return None
    best_before = max(history[: -config.patience])
    recent_best = max(history[-config.patience:])
    if recent_best < best_before + config.min_delta:
        return "no_improvement"
    return None
