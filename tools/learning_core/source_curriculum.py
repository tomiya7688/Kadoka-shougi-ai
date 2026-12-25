"""次の学習 batch の source 配分を、弱点・対戦・不確実性・忘却の信号から決める。固定比率は使わない。

配分は「最低 coverage」「無作為監査」「信号に応じた適応分」の 3 つを足して作る。
最低 coverage と監査は信号に依らず全 source へ配り、一時的な弱点への過適応を防ぐ。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Dict, List, Mapping

# 学習データの出所（Issue #263 の source 候補）。配分の並び順はこの順。
SOURCE_SELF_PLAY = "self_play"
SOURCE_OTHER_VS_OTHER = "other_vs_other"
SOURCE_OLD_GENERATION = "old_generation"
SOURCE_RANDOM_OR_BLUNDER_AVOIDING = "random_or_blunder_avoiding"
SOURCE_HARD_POSITION = "hard_position"
SOURCE_RARE_ARCHIVE = "rare_archive"
SOURCE_EXTERNAL_DATA = "external_data"
SOURCE_RELABELED_DATA = "relabeled_data"
ALL_SOURCES = (
    SOURCE_SELF_PLAY,
    SOURCE_OTHER_VS_OTHER,
    SOURCE_OLD_GENERATION,
    SOURCE_RANDOM_OR_BLUNDER_AVOIDING,
    SOURCE_HARD_POSITION,
    SOURCE_RARE_ARCHIVE,
    SOURCE_EXTERNAL_DATA,
    SOURCE_RELABELED_DATA,
)

# 割合の合計と比較するときの許容誤差。
_SUM_TOLERANCE = 1e-9


# {
#   "責務": {"SourceSignals": "1 つの source の 4 種類の信号（0 以上 1 以下の正規化済みの値）を保持する"},
#   "フィールド": {
#     "validation_weakness": "検証データでの弱さ（誤り率など。大きいほど弱い）",
#     "league_matchup": "リーグの対戦で負けた割合（大きいほど苦手な対戦）",
#     "uncertainty": "予測の不確実性（大きいほど学習の余地が大きい）",
#     "forgetting": "前回より落ちた検証成績の割合（大きいほど忘れている）"
#   },
#   "エラー": {"ValueError": "いずれかが有限でない、または 0 以上 1 以下の範囲外のとき送出される"},
#   "補足": ["正規化は呼び出し側で行う。信号の測定元は本モジュールの外にある"]
# }
@dataclass(frozen=True)
class SourceSignals:
    validation_weakness: float
    league_matchup: float
    uncertainty: float
    forgetting: float

    # {
    #   "責務": {"__post_init__": "全信号が有限で 0 以上 1 以下かを検証する"},
    #   "処理": ["各フィールドを順に検査する", "範囲外なら ValueError を送出する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "信号が有限でない、または 0 以上 1 以下の範囲外"}
    # }
    def __post_init__(self) -> None:
        for name in ("validation_weakness", "league_matchup", "uncertainty", "forgetting"):
            value = getattr(self, name)
            if not math.isfinite(value) or not 0.0 <= value <= 1.0:
                raise ValueError(f"{name} は 0 以上 1 以下の有限な値です: {value}")


# {
#   "責務": {"CurriculumPolicy": "最低 coverage・監査割合・適応分の上限・信号の重みを設定する"},
#   "フィールド": {
#     "min_coverage": "各 source に必ず配る最低割合（0 以上 1 未満）",
#     "audit_share": "信号に依らず全 source へ一様に配る無作為監査の合計割合（0 以上 1 以下）",
#     "max_adaptive_ratio": "適応分の総量に対する 1 source の上限（(0, 1] の値。1/件数 以上が必要）",
#     "weakness_weight": "検証の弱さの重み（0 以上）",
#     "matchup_weight": "リーグ対戦の重み（0 以上）",
#     "uncertainty_weight": "不確実性の重み（0 以上）",
#     "forgetting_weight": "忘却の重み（0 以上）"
#   },
#   "エラー": {"ValueError": "割合が範囲外、重みが負・有限でない、または重みの合計が 0 のとき送出される"},
#   "補足": [
#     "既定値は初期値。学習結果の蓄積で調整する（調整の根拠は未実装。依存: 学習結果の記録）",
#     "重みは 4 つとも 0.25 の等配分。特定の信号を優先する根拠が無いため"
#   ]
# }
@dataclass(frozen=True)
class CurriculumPolicy:
    min_coverage: float = 0.02
    audit_share: float = 0.10
    max_adaptive_ratio: float = 0.25
    weakness_weight: float = 0.25
    matchup_weight: float = 0.25
    uncertainty_weight: float = 0.25
    forgetting_weight: float = 0.25

    # {
    #   "責務": {"__post_init__": "方針の値が範囲内かを検証する"},
    #   "処理": ["割合が範囲内かを検査する", "重みが有限で 0 以上かを検査する", "重みの合計が 0 でないかを検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "値が範囲外、または重みの合計が 0"}
    # }
    def __post_init__(self) -> None:
        if not math.isfinite(self.min_coverage) or not 0.0 <= self.min_coverage < 1.0:
            raise ValueError("min_coverage は 0 以上 1 未満です")
        if not math.isfinite(self.audit_share) or not 0.0 <= self.audit_share <= 1.0:
            raise ValueError("audit_share は 0 以上 1 以下です")
        if not math.isfinite(self.max_adaptive_ratio) or not 0.0 < self.max_adaptive_ratio <= 1.0:
            raise ValueError("max_adaptive_ratio は 0 より大きく 1 以下です")
        weights = (
            self.weakness_weight,
            self.matchup_weight,
            self.uncertainty_weight,
            self.forgetting_weight,
        )
        for w in weights:
            if not math.isfinite(w) or w < 0.0:
                raise ValueError("信号の重みは 0 以上の有限な値です")
        if sum(weights) <= 0.0:
            raise ValueError("信号の重みの合計は 0 より大きい必要があります")


# {
#   "責務": {"_need_of": "1 source の信号を重み付き平均して需要（0 以上 1 以下）を求める"},
#   "処理": ["4 信号に重みを掛けて合計する", "重みの合計で割る"],
#   "引数": {"signals": "1 source の信号", "policy": "信号の重み"},
#   "戻り値": {"need": "需要（0 以上 1 以下）"}
# }
def _need_of(signals: SourceSignals, policy: CurriculumPolicy) -> float:
    weighted = (
        policy.weakness_weight * signals.validation_weakness
        + policy.matchup_weight * signals.league_matchup
        + policy.uncertainty_weight * signals.uncertainty
        + policy.forgetting_weight * signals.forgetting
    )
    total = policy.weakness_weight + policy.matchup_weight + policy.uncertainty_weight + policy.forgetting_weight
    return weighted / total


# {
#   "責務": {"_fill_adaptive": "適応分を需要の比で配り、1 source の上限を超えた分は上限で止めて残りを他へ回す"},
#   "処理": [
#     "残りの需要の比で配る（需要の合計が 0 なら一様）",
#     "上限を超える source は上限で固定し、残りを残る source へ配り直す",
#     "上限を超える source が無くなったら終える"
#   ],
#   "引数": {"needs": "source ごとの需要", "pool": "適応分の総量", "cap": "1 source の上限量"},
#   "戻り値": {"alloc": "source ごとの適応分（needs と同じ並び）"},
#   "補足": ["cap * 件数 >= pool を呼び出し前に検査している前提"]
# }
def _fill_adaptive(needs: List[float], pool: float, cap: float) -> List[float]:
    alloc = [0.0] * len(needs)
    active = list(range(len(needs)))
    remaining = pool
    while active:
        total = sum(needs[i] for i in active)
        if total <= 0.0:
            props = {i: 1.0 / len(active) for i in active}
        else:
            props = {i: needs[i] / total for i in active}
        over = [i for i in active if remaining * props[i] > cap]
        if not over:
            for i in active:
                alloc[i] = remaining * props[i]
            break
        for i in over:
            alloc[i] = cap
        remaining = max(0.0, remaining - cap * len(over))
        active = [i for i in active if i not in over]
    return alloc


# {
#   "責務": {"compute_source_distribution": "次の batch の source 配分（割合の合計 1）を信号から決める"},
#   "処理": [
#     "信号の source 名を検証し、ALL_SOURCES の順に並べる",
#     "件数に対して最低 coverage・監査・上限の組が成り立つかを検査する",
#     "各 source に最低 coverage と監査分を配る",
#     "残りの適応分を需要の比で、上限を守って配る"
#   ],
#   "引数": {
#     "signals": "source 名から SourceSignals への対応。含まれない source は配分しない",
#     "policy": "配分の方針（既定値は CurriculumPolicy()）"
#   },
#   "戻り値": {"distribution": "source 名から割合への辞書（ALL_SOURCES の順、合計は 1）"},
#   "エラー": {
#     "ValueError": "信号が空、未知の source がある、件数に対して最低 coverage と監査の合計が 1 を超える、または上限が小さすぎて割合の合計 1 を作れない"
#   },
#   "副作用": {},
#   "補足": [
#     "最低 coverage と監査は需要に依らず配るため、弱点が一時的でも他の source が 0 にならない",
#     "外部データや再評価データが無い期間は、その source を signals に含めない"
#   ]
# }
def compute_source_distribution(
    signals: Mapping[str, SourceSignals],
    policy: CurriculumPolicy = CurriculumPolicy(),
) -> Dict[str, float]:
    if not signals:
        raise ValueError("信号が空です。少なくとも 1 つの source が必要です")
    unknown = [name for name in signals if name not in ALL_SOURCES]
    if unknown:
        raise ValueError(f"未知の source です: {sorted(unknown)}")
    sources = [name for name in ALL_SOURCES if name in signals]
    n = len(sources)
    if n * policy.min_coverage + policy.audit_share > 1.0 + _SUM_TOLERANCE:
        raise ValueError("件数に対して最低 coverage と監査の合計が 1 を超えます")
    if n * policy.max_adaptive_ratio < 1.0 - _SUM_TOLERANCE:
        raise ValueError("max_adaptive_ratio が小さすぎ、割合の合計 1 を作れません")

    pool = max(0.0, 1.0 - n * policy.min_coverage - policy.audit_share)
    cap = pool * policy.max_adaptive_ratio
    needs = [_need_of(signals[name], policy) for name in sources]
    adaptive = _fill_adaptive(needs, pool, cap)
    audit_each = policy.audit_share / n

    distribution: Dict[str, float] = {}
    for name, extra in zip(sources, adaptive):
        distribution[name] = policy.min_coverage + audit_each + extra
    return distribution


# {
#   "責務": {"allocate_batch_counts": "source 配分（割合）を、1 batch の件数（整数）へ最大剰余法で割り振る"},
#   "処理": [
#     "割合が有限で 0 以上か、合計が 1 に近いかを検査する",
#     "各 source の件数を切り捨てて整数の基本分を作る",
#     "不足分を、小数部の大きい順に 1 件ずつ配る（同じ小数部は ALL_SOURCES の順）",
#     "件数の合計が batch_size と一致することを保証する"
#   ],
#   "引数": {
#     "distribution": "source 名から割合への辞書（compute_source_distribution の戻り値）",
#     "batch_size": "1 batch の件数（1 以上の整数）"
#   },
#   "戻り値": {"counts": "source 名から件数への辞書（ALL_SOURCES の順、合計は batch_size）"},
#   "エラー": {
#     "ValueError": "配分が空、未知の source がある、割合が有限でない・負・合計が 1 から外れる、または batch_size が 1 未満"
#   },
#   "副作用": {},
#   "補足": [
#     "batch_size が小さいと最低 coverage の件数が 0 になりうる。小 batch の下限保証は仕様が未確定のため未実装（依存: 学習 batch 仕様。Issue #263）",
#     "学習ループへの接続は未実装（依存: trainer.py / dataset_stream.py の batch 作成）"
#   ]
# }
def allocate_batch_counts(distribution: Mapping[str, float], batch_size: int) -> Dict[str, int]:
    if not isinstance(batch_size, int) or isinstance(batch_size, bool) or batch_size < 1:
        raise ValueError("batch_size は 1 以上の整数です")
    if not distribution:
        raise ValueError("配分が空です。少なくとも 1 つの source が必要です")
    unknown = [name for name in distribution if name not in ALL_SOURCES]
    if unknown:
        raise ValueError(f"未知の source です: {sorted(unknown)}")
    for name, share in distribution.items():
        if not math.isfinite(share) or share < 0.0:
            raise ValueError(f"{name} の割合は 0 以上の有限な値です: {share}")
    total = sum(distribution.values())
    if abs(total - 1.0) > 1e-6:
        raise ValueError(f"配分の合計は 1 である必要があります: {total}")

    # 並び順は ALL_SOURCES の順に固定し、同じ小数部のときも結果が変わらないようにする。
    sources = [name for name in ALL_SOURCES if name in distribution]
    exact = {name: distribution[name] * batch_size for name in sources}
    counts = {name: int(math.floor(exact[name])) for name in sources}
    shortfall = batch_size - sum(counts.values())
    if shortfall < 0 or shortfall > len(sources):
        raise ValueError("配分の合計が 1 から外れており、件数を割り振れません")
    by_remainder = sorted(sources, key=lambda name: (-(exact[name] - counts[name]), sources.index(name)))
    for name in by_remainder[:shortfall]:
        counts[name] += 1
    return counts
