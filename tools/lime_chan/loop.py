"""失敗から学習し、再テストと League で採否を決める 1 周期の流れを定める（Issue #310 の中核ループ）。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Callable, Mapping

from curriculum import CurriculumState, adjust_curriculum, split_batch

# League 勝率の採用下限（0.5 は基準と同等）。仮の値: #310
LEAGUE_FLOOR = 0.5
# 1 周期の学習バッチの大きさ。仮の値: #310
BATCH_SIZE = 64


# {
#   "責務": {"LoopError": "周期の入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"LoopError": "失敗率や勝率が範囲外、または有限でないとき送出される"}
# }
class LoopError(ValueError):
    pass


# {
#   "責務": {"EvidenceEntry": "1 周期の見立て、変更、再テストの結果、採否と理由を保持する（何を変えて強くなったかの記録）"},
#   "フィールド": {
#     "cycle": "周期の番号",
#     "hypothesis": "失敗の見立て（根本原因の説明）",
#     "change": "学習で変えた内容（バッチの配分、生成した変種など）",
#     "failure_rate_before": "学習前の失敗率（低いほど良い）",
#     "failure_rate_after": "学習後の失敗率",
#     "league_win_rate": "現在の採用版に対する勝率（0.5 が同等）",
#     "decision": "accept または reject",
#     "reason": "採否の理由",
#     "compute_spent": "この周期で使った計算量"
#   }
# }
@dataclass(frozen=True)
class EvidenceEntry:
    cycle: int
    hypothesis: str
    change: str
    failure_rate_before: float
    failure_rate_after: float
    league_win_rate: float
    decision: str
    reason: str
    compute_spent: float


# {
#   "責務": {"LoopResult": "1 周期の証拠と、次の周期へ渡す難易度・比率を保持する"},
#   "フィールド": {
#     "evidence": "EvidenceEntry",
#     "checkpoint": "学習で作った checkpoint の ID（学習を採らなければ None）",
#     "next_state": "次の周期の CurriculumState"
#   }
# }
@dataclass(frozen=True)
class LoopResult:
    evidence: EvidenceEntry
    checkpoint: str | None
    next_state: CurriculumState


# {
#   "責務": {"run_focused_cycle": "失敗から 1 周期だけ学習し、再テストと League で採否を決める"},
#   "処理": [
#     "入力を検査し、バッチの件数を区分の比率から割り振る",
#     "学習し、checkpoint と使った計算量を得る",
#     "再テストの失敗率と League の勝率を測る",
#     "失敗率が下がらなければ採らない（克服できない）",
#     "League 勝率が LEAGUE_FLOOR 未満なら採らない（League を悪化させた改善は採用しない）",
#     "次の周期の難易度と比率を、今回の成功率で調整する",
#     "証拠を 1 件残す"
#   ],
#   "引数": {
#     "cycle": "周期の番号（0 以上）",
#     "state": "今の CurriculumState",
#     "failure_rate_before": "学習前の失敗率（0 から 1）",
#     "hypothesis": "失敗の見立て（空でない文字列）",
#     "change": "変更内容の説明（空でない文字列）",
#     "train": "バッチの件数を受け取り、(checkpoint の ID, 使った計算量) を返す関数",
#     "retest": "checkpoint の ID を受け取り、学習後の失敗率を返す関数",
#     "league_win_rate": "checkpoint の ID を受け取り、現在の採用版に対する勝率を返す関数",
#     "batch_size": "バッチの大きさ（省略時は BATCH_SIZE）"
#   },
#   "戻り値": {"result": "LoopResult"},
#   "副作用": ["train・retest・league_win_rate を呼び出す（学習と対局を行う）"],
#   "エラー": {"LoopError": "失敗率・勝率が範囲外、または見立て・変更が空のとき"}
# }
def run_focused_cycle(
    cycle: int,
    state: CurriculumState,
    failure_rate_before: float,
    hypothesis: str,
    change: str,
    train: Callable[[Mapping[str, int]], tuple[str, float]],
    retest: Callable[[str], float],
    league_win_rate: Callable[[str], float],
    batch_size: int = BATCH_SIZE,
) -> LoopResult:
    if cycle < 0:
        raise LoopError("周期は 0 以上で指定してください")
    if not math.isfinite(failure_rate_before) or not 0 <= failure_rate_before <= 1:
        raise LoopError("失敗率は 0 から 1 の有限な数で指定してください")
    if not hypothesis.strip() or not change.strip():
        raise LoopError("見立てと変更内容は空にできません")

    # バッチの件数は、区分の比率から決める（通常の再生を含む）。
    counts = split_batch(batch_size, state.mix)
    checkpoint, compute = train(counts)
    failure_after = retest(checkpoint)
    league = league_win_rate(checkpoint)
    for name, value in (("再テストの失敗率", failure_after), ("League の勝率", league)):
        if not math.isfinite(value) or not 0 <= value <= 1:
            raise LoopError(f"{name} は 0 から 1 の有限な数で返してください")

    if failure_after >= failure_rate_before:
        decision, reason = "reject", "失敗率が下がらず、克服できなかった"
    elif league < LEAGUE_FLOOR:
        decision, reason = "reject", f"League 勝率 {league:.3f} が {LEAGUE_FLOOR} 未満で、League を悪化させた"
    else:
        decision, reason = "accept", "失敗率が下がり、League を悪化させなかった"

    # 次の周期の難易度は、今回の克服の成功率で決める（克服できたら、さらに難しい特訓へ）。
    next_state = adjust_curriculum(state, 1.0 - failure_after)
    evidence = EvidenceEntry(
        cycle=cycle,
        hypothesis=hypothesis,
        change=change,
        failure_rate_before=failure_rate_before,
        failure_rate_after=failure_after,
        league_win_rate=league,
        decision=decision,
        reason=reason,
        compute_spent=compute,
    )
    return LoopResult(
        evidence=evidence,
        checkpoint=checkpoint if decision == "accept" else None,
        next_state=next_state,
    )
