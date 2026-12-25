"""Expert Iteration の世代ごとの provenance 記録と、循環を続けるかどうかの判定を純粋関数で置く。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Sequence

from learning_core.exit_targets import ExitTarget


# {
#   "責務": {"ExItGenerationRecord": "1 世代分の教師と生徒の識別名、教師目標の件数、Full 手の観測の要約を表す（provenance）"},
#   "フィールド": {
#     "generation": "世代番号（0 以上）",
#     "expert_label": "教師（expert）の識別名（空でない文字列）",
#     "apprentice_label": "生徒（apprentice）の識別名（空でない文字列）",
#     "teacher_count": "作った教師目標の件数（0 以上）",
#     "observed_count": "観測（Full 手）の重みが 0 より大きかった件数（0 以上 teacher_count 以下）",
#     "mean_observed_weight": "観測の重みの平均（0 以上 1 以下）。観測が 0 件のときは 0.0"
#   },
#   "補足": ["値は作成時に検査し、不正な記録は作らない"]
# }
@dataclass(frozen=True)
class ExItGenerationRecord:
    generation: int
    expert_label: str
    apprentice_label: str
    teacher_count: int
    observed_count: int
    mean_observed_weight: float

    # {
    #   "責務": {"__post_init__": "フィールドの範囲と空文字でないことを作成時に検査する"},
    #   "処理": [
    #     "世代番号と件数が非負の整数であることを確かめる",
    #     "観測件数が教師件数以下であることを確かめる",
    #     "識別名が空でないことを確かめる",
    #     "平均重みが 0 以上 1 以下の有限な数であり、観測が 0 件なら 0.0 であることを確かめる"
    #   ],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "いずれかの範囲や形式が不正"},
    #   "副作用": {}
    # }
    def __post_init__(self) -> None:
        for name, value in (
            ("generation", self.generation),
            ("teacher_count", self.teacher_count),
            ("observed_count", self.observed_count),
        ):
            if isinstance(value, bool) or not isinstance(value, int) or value < 0:
                raise ValueError(f"{name} は 0 以上の整数である必要があります")
        if self.observed_count > self.teacher_count:
            raise ValueError("observed_count は teacher_count 以下である必要があります")
        if not self.expert_label or not self.apprentice_label:
            raise ValueError("expert_label と apprentice_label は空でない必要があります")
        if not (math.isfinite(self.mean_observed_weight) and 0.0 <= self.mean_observed_weight <= 1.0):
            raise ValueError("mean_observed_weight は 0 以上 1 以下の有限な数である必要があります")
        if self.observed_count == 0 and self.mean_observed_weight != 0.0:
            raise ValueError("観測が 0 件のときの mean_observed_weight は 0.0 である必要があります")


# {
#   "責務": {"summarize_generation": "1 世代分の教師目標から provenance 記録を作る"},
#   "処理": [
#     "重みが 0 より大きい目標を観測（Full 手を使った目標）として数える",
#     "観測の重みの平均を取る（観測が 0 件なら 0.0）",
#     "ExItGenerationRecord を作る（不正な値は記録側の検査で拒否する）"
#   ],
#   "引数": {
#     "targets": "1 世代分の ExitTarget の列",
#     "generation": "世代番号（0 以上）",
#     "expert_label": "教師の識別名（空でない文字列）",
#     "apprentice_label": "生徒の識別名（空でない文字列）"
#   },
#   "戻り値": {"record": "ExItGenerationRecord"},
#   "エラー": {"ValueError": "記録の検査で不正と判定された場合（空の targets は件数 0 の記録として扱う）"},
#   "副作用": {}
# }
def summarize_generation(
    targets: Sequence[ExitTarget],
    generation: int,
    expert_label: str,
    apprentice_label: str,
) -> ExItGenerationRecord:
    weights = [float(t.observed_weight) for t in targets if t.observed_weight > 0.0]
    mean_weight = sum(weights) / len(weights) if weights else 0.0
    return ExItGenerationRecord(
        generation=generation,
        expert_label=expert_label,
        apprentice_label=apprentice_label,
        teacher_count=len(targets),
        observed_count=len(weights),
        mean_observed_weight=mean_weight,
    )


# {
#   "責務": {"ExItCyclePolicy": "循環を続ける上限と、次の世代へ進むための最小の教師件数を表す"},
#   "フィールド": {
#     "max_generations": "世代数の上限（1 以上）。既定 3 は仮の値（#233）",
#     "min_teacher_count": "次の世代へ進むのに必要な教師目標の最小件数（0 以上）。既定 1000 は仮の値（#233）"
#   },
#   "補足": [
#     "既定値は学習の検証で決める対象で、この値を最終値とは扱わない（#233）",
#     "対局による採用判定（gate）は対局評価の仕様に依存するため、この方針には含めない（#233 の依存項目）"
#   ]
# }
@dataclass(frozen=True)
class ExItCyclePolicy:
    max_generations: int = 3  # 仮の値（#233）
    min_teacher_count: int = 1000  # 仮の値（#233）

    # {
    #   "責務": {"__post_init__": "方針の値が範囲内であることを作成時に検査する"},
    #   "処理": ["max_generations が 1 以上、min_teacher_count が 0 以上の整数であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"ValueError": "範囲外または整数でない"},
    #   "副作用": {}
    # }
    def __post_init__(self) -> None:
        if isinstance(self.max_generations, bool) or not isinstance(self.max_generations, int) or self.max_generations < 1:
            raise ValueError("max_generations は 1 以上の整数である必要があります")
        if isinstance(self.min_teacher_count, bool) or not isinstance(self.min_teacher_count, int) or self.min_teacher_count < 0:
            raise ValueError("min_teacher_count は 0 以上の整数である必要があります")


# {
#   "責務": {"CycleDecision": "次の世代へ進むかどうかの判定結果と、その理由を表す"},
#   "フィールド": {
#     "proceed": "次の世代へ進むなら True",
#     "reason": "判定の理由（日本語の短い文）"
#   }
# }
@dataclass(frozen=True)
class CycleDecision:
    proceed: bool
    reason: str


# {
#   "責務": {"decide_next_generation": "直前に完了した世代の記録から、次の世代へ進むかを決める"},
#   "処理": [
#     "完了した世代の教師件数が min_teacher_count 未満なら進まない（教師が不足）",
#     "次の世代番号が max_generations 以上なら進まない（上限に達した）",
#     "どちらにも当たらなければ進む"
#   ],
#   "引数": {
#     "last": "直前に完了した世代の ExItGenerationRecord",
#     "policy": "循環の方針（ExItCyclePolicy）"
#   },
#   "戻り値": {"decision": "CycleDecision（進むかどうかと理由）"},
#   "エラー": {"TypeError": "引数の型が想定と異なる場合"},
#   "副作用": {},
#   "補足": ["世代番号は 0 始まり。直前の世代が 0 のとき、次は 1 になる"]
# }
def decide_next_generation(last: ExItGenerationRecord, policy: ExItCyclePolicy) -> CycleDecision:
    if not isinstance(last, ExItGenerationRecord) or not isinstance(policy, ExItCyclePolicy):
        raise TypeError("last は ExItGenerationRecord、policy は ExItCyclePolicy である必要があります")
    if last.teacher_count < policy.min_teacher_count:
        return CycleDecision(False, "教師目標が最小件数に満たないため止める")
    if last.generation + 1 >= policy.max_generations:
        return CycleDecision(False, "世代数の上限に達したため止める")
    return CycleDecision(True, "次の世代へ進む")
