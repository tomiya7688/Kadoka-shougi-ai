"""失敗の根本原因の候補、最初に検出できた悪手、hard-negative の優先度を求める（Issue #310）。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Any, Mapping, Sequence

from manifest import DEFAULT_SETTINGS
from schema import BASE_TAXONOMY


# {
#   "責務": {"AnalysisError": "解析の入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"AnalysisError": "値が有限でない、範囲外、または一覧が空のとき送出される"}
# }
class AnalysisError(ValueError):
    pass


# {
#   "責務": {"FailureEvidence": "1 局面の失敗について、根本原因の判定に使う観測をまとめて保持する"},
#   "フィールド": {
#     "actual_move": "実際に指した手",
#     "shallow_move": "浅い探索の最善手",
#     "deep_move": "深い探索（または別の評価器）の最善手",
#     "expert_moves": "複数の Expert（評価器）の名前から最善手への対応",
#     "confidence": "失敗時の確信度 0 から 1",
#     "eval_drop_cp": "評価の急落量（センチポーン、0 以上）",
#     "time_used_ratio": "使った持ち時間の割合（0 以上。1 以上は時間切れ）",
#     "ood_score": "学習分布からの外れ具合 0 から 1",
#     "budget_exhausted": "探索の予算を使い切ったか",
#     "opening_phase": "序盤の局面か",
#     "endgame_phase": "終盤の局面か",
#     "opponent_pattern_known": "相手の既知の癖に当たった局面か"
#   },
#   "補足": ["値の範囲は __post_init__ で検査する"]
# }
@dataclass(frozen=True)
class FailureEvidence:
    actual_move: str
    shallow_move: str
    deep_move: str
    expert_moves: Mapping[str, str]
    confidence: float
    eval_drop_cp: float
    time_used_ratio: float
    ood_score: float
    budget_exhausted: bool = False
    opening_phase: bool = False
    endgame_phase: bool = False
    opponent_pattern_known: bool = False

    # {
    #   "責務": {"__post_init__": "観測の値が解析できる範囲か検査する"},
    #   "処理": ["確信度と ood_score が 0 から 1 か検査する", "急落量と時間の割合が 0 以上の有限な数か検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"AnalysisError": "範囲外または有限でないとき"}
    # }
    def __post_init__(self) -> None:
        for name in ("confidence", "ood_score"):
            value = getattr(self, name)
            if not math.isfinite(value) or not 0 <= value <= 1:
                raise AnalysisError(f"{name} は 0 から 1 の有限な数で指定してください")
        for name in ("eval_drop_cp", "time_used_ratio"):
            value = getattr(self, name)
            if not math.isfinite(value) or value < 0:
                raise AnalysisError(f"{name} は 0 以上の有限な数で指定してください")


# {
#   "責務": {"RootCauseCandidate": "根本原因の候補 1 件（分類、スコア、理由）を保持する"},
#   "フィールド": {"tag": "根本原因の分類名", "score": "0 から 1 のスコア", "reason": "スコアの理由"},
#   "補足": ["score が settings の下限未満の候補は、採用されない"]
# }
@dataclass(frozen=True)
class RootCauseCandidate:
    tag: str
    score: float
    reason: str


# {
#   "責務": {"root_cause_candidates": "観測から、根本原因の候補を分類ごとのスコアで求める"},
#   "処理": [
#     "候補の規則ごとにスコアと理由を求める（規則は下の表に対応する）",
#     "下限以上のスコアの候補だけを残す",
#     "スコアの高い順、同点は分類名順に並べる",
#     "1 件も残らないときは evaluation_error を理由つきの既定候補として返す"
#   ],
#   "引数": {"evidence": "判定に使う FailureEvidence", "settings": "既定値の辞書（省略時は DEFAULT_SETTINGS）"},
#   "戻り値": {"candidates": "RootCauseCandidate の一覧（1 件以上）"},
#   "補足": [
#     "horizon_search: 深い探索の手が実際の手と違う",
#     "move_ordering_budget: 探索の予算を使い切った",
#     "uncertainty_calibration: 高確信で誤った",
#     "evaluation_error: 評価器の多数が実際の手と違う",
#     "endgame_weakness / opening_weakness: 急落が大きい序盤・終盤",
#     "time_management: 持ち時間を使い切った",
#     "distribution_shift: 学習分布からの外れ具合",
#     "opponent_exploit: 相手の既知の癖に当たった",
#     "tactical_oversight: 急落が大きく、どの評価器も実際の手を選ばなかった"
#   ]
# }
def root_cause_candidates(evidence: FailureEvidence, settings: Mapping[str, Any] | None = None) -> list[RootCauseCandidate]:
    cfg = dict(DEFAULT_SETTINGS if settings is None else settings)
    drop_threshold = cfg["eval_drop_threshold_cp"]
    scored: list[RootCauseCandidate] = []

    def add(tag: str, score: float, reason: str) -> None:
        if score > 0:
            scored.append(RootCauseCandidate(tag=tag, score=min(1.0, score), reason=reason))

    if evidence.deep_move != evidence.actual_move:
        add("horizon_search", 0.9, "深い探索の最善手が、実際に指した手と違う")
    if evidence.budget_exhausted:
        add("move_ordering_budget", 0.8, "探索の予算を使い切った")
    if evidence.confidence >= cfg["high_confidence_threshold"]:
        add("uncertainty_calibration", evidence.confidence, "高い確信度で誤った")
    experts = list(evidence.expert_moves.values())
    if experts:
        disagree = sum(1 for move in experts if move != evidence.actual_move) / len(experts)
        add("evaluation_error", disagree, "評価器の割合が、実際の手と違う手を選んだ")
    if evidence.endgame_phase and evidence.eval_drop_cp >= drop_threshold:
        add("endgame_weakness", 0.7, "終盤で評価が大きく急落した")
    if evidence.opening_phase and evidence.eval_drop_cp >= drop_threshold:
        add("opening_weakness", 0.7, "序盤で評価が大きく急落した")
    if evidence.time_used_ratio >= 1.0:
        add("time_management", 1.0, "持ち時間を使い切った")
    add("distribution_shift", evidence.ood_score, "学習分布からの外れが大きい")
    if evidence.opponent_pattern_known:
        add("opponent_exploit", 0.6, "相手の既知の癖に当たった")
    no_expert_picked = bool(experts) and all(move != evidence.actual_move for move in experts)
    if evidence.eval_drop_cp >= drop_threshold and no_expert_picked:
        add("tactical_oversight", 0.6, "評価の急落が大きく、どの評価器も実際の手を選ばなかった")

    threshold = cfg["root_cause_min_score"]
    kept = [candidate for candidate in scored if candidate.score >= threshold]
    kept.sort(key=lambda candidate: (-candidate.score, candidate.tag))
    if not kept:
        # 明確な候補が無いときは、評価器の誤りを既定の候補として理由つきで返す。
        return [RootCauseCandidate(tag="evaluation_error", score=0.0, reason="明確な候補が無いため既定の候補を置く")]
    return kept


# {
#   "責務": {"earliest_detectable_mistake": "自分の評価の列から、最初に大きな急落が起きた手数を求める"},
#   "処理": ["列の各値について、直前の値からの急落を求める", "急落が閾値以上になった最初の添字を返す"],
#   "引数": {
#     "own_evals": "自分の手番ごとの評価値（センチポーン、手番視点）",
#     "threshold_cp": "急落とみなす閾値（省略時は DEFAULT_SETTINGS の eval_drop_threshold_cp）"
#   },
#   "戻り値": {"index": "急落が最初に起きた添字（1 以上）。急落が無ければ None"},
#   "エラー": {"AnalysisError": "値が有限でないとき、または閾値が負のとき"},
#   "補足": ["最終の敗着だけでなく、ここで返る手を早期の検出点として記録する"]
# }
def earliest_detectable_mistake(own_evals: Sequence[float], threshold_cp: float | None = None) -> int | None:
    threshold = DEFAULT_SETTINGS["eval_drop_threshold_cp"] if threshold_cp is None else threshold_cp
    if threshold < 0 or not math.isfinite(threshold):
        raise AnalysisError("閾値は 0 以上の有限な数で指定してください")
    for value in own_evals:
        if not math.isfinite(value):
            raise AnalysisError("評価値は有限な数で指定してください")
    for index in range(1, len(own_evals)):
        if own_evals[index - 1] - own_evals[index] >= threshold:
            return index
    return None


# {
#   "責務": {"severity_from_drop": "総急落量を 0 から 1 の深刻度へ写す"},
#   "処理": ["総急落量を上限で割る", "0 から 1 の範囲に収める"],
#   "引数": {"total_drop_cp": "総急落量（0 以上）", "cap_cp": "1 とみなす急落量（正の値）"},
#   "戻り値": {"severity": "0 から 1 の深刻度"},
#   "エラー": {"AnalysisError": "急落量が負、または上限が正でないとき"}
# }
def severity_from_drop(total_drop_cp: float, cap_cp: float | None = None) -> float:
    cap = DEFAULT_SETTINGS["regret_cap_cp"] if cap_cp is None else cap_cp
    if not math.isfinite(total_drop_cp) or total_drop_cp < 0:
        raise AnalysisError("急落量は 0 以上の有限な数で指定してください")
    if not math.isfinite(cap) or cap <= 0:
        raise AnalysisError("上限は正の有限な数で指定してください")
    return min(1.0, total_drop_cp / cap)


# {
#   "責務": {"CandidatePosition": "hard-negative の候補となる局面の観測を保持する"},
#   "フィールド": {
#     "failure_id": "局面の失敗 ID",
#     "margin_cp": "最善手と次善手の評価差（センチポーン、0 以上）",
#     "shallow_correct": "浅い探索が正解の手を選んだか",
#     "deep_correct": "深い探索が正解の手を選んだか",
#     "similar_reversed": "見た目が似ているが正解が逆の局面か",
#     "disagreement": "評価器の割れ具合 0 から 1",
#     "confidence": "確信度 0 から 1",
#     "was_wrong": "自分が誤ったか",
#     "severity": "深刻度 0 から 1"
#   }
# }
@dataclass(frozen=True)
class CandidatePosition:
    failure_id: str
    margin_cp: float
    shallow_correct: bool
    deep_correct: bool
    similar_reversed: bool
    disagreement: float
    confidence: float
    was_wrong: bool
    severity: float


# {
#   "責務": {"HardNegative": "hard-negative として選ばれた局面と、その理由と優先度を保持する"},
#   "フィールド": {
#     "failure_id": "局面の失敗 ID",
#     "reasons": "当てはまった理由の一覧",
#     "priority": "優先度（大きいほど先に学習する）",
#     "score": "同じ優先度の中の並び順に使う得点"
#   }
# }
@dataclass(frozen=True)
class HardNegative:
    failure_id: str
    reasons: tuple[str, ...]
    priority: int
    score: float


# 理由ごとの優先度。高確信の誤りを最も高くする（Issue #310「最高優先度の教材候補」）。
HARD_NEGATIVE_WEIGHTS = {
    "high_confidence_error": 4,
    "shallow_wrong_deep_right": 2,
    "expert_split": 2,
    "close_but_important": 2,
    "similar_but_reversed": 2,
}


# {
#   "責務": {"mine_hard_negatives": "候補局面から hard-negative を選び、優先度の高い順に並べる"},
#   "処理": [
#     "候補ごとに当てはまる理由を求める（HARD_NEGATIVE_WEIGHTS の理由）",
#     "理由が 1 つも無い候補は捨てる",
#     "優先度は当てはまった理由の最大の重み、得点は重みの和と深刻度の和",
#     "優先度、得点、失敗 ID の順に並べ、上位 top_k 件を返す"
#   ],
#   "引数": {
#     "candidates": "CandidatePosition の一覧",
#     "top_k": "返す件数の上限（None なら全件）",
#     "settings": "既定値の辞書（省略時は DEFAULT_SETTINGS）"
#   },
#   "戻り値": {"items": "HardNegative の一覧"},
#   "エラー": {"AnalysisError": "top_k が 0 未満、または深刻度や確信度が範囲外のとき"}
# }
def mine_hard_negatives(
    candidates: Sequence[CandidatePosition],
    top_k: int | None = None,
    settings: Mapping[str, Any] | None = None,
) -> list[HardNegative]:
    cfg = dict(DEFAULT_SETTINGS if settings is None else settings)
    if top_k is not None and top_k < 0:
        raise AnalysisError("top_k は 0 以上で指定してください")
    items: list[HardNegative] = []
    for item in candidates:
        for name in ("confidence", "severity", "disagreement"):
            value = getattr(item, name)
            if not math.isfinite(value) or not 0 <= value <= 1:
                raise AnalysisError(f"{name} は 0 から 1 の有限な数で指定してください")
        reasons: list[str] = []
        if item.was_wrong and item.confidence >= cfg["high_confidence_threshold"]:
            reasons.append("high_confidence_error")
        if not item.shallow_correct and item.deep_correct:
            reasons.append("shallow_wrong_deep_right")
        if item.disagreement >= cfg["disagreement_threshold"]:
            reasons.append("expert_split")
        if item.margin_cp <= cfg["close_margin_cp"]:
            reasons.append("close_but_important")
        if item.similar_reversed:
            reasons.append("similar_but_reversed")
        if not reasons:
            continue
        priority = max(HARD_NEGATIVE_WEIGHTS[name] for name in reasons)
        score = sum(HARD_NEGATIVE_WEIGHTS[name] for name in reasons) + item.severity
        items.append(HardNegative(failure_id=item.failure_id, reasons=tuple(reasons), priority=priority, score=score))
    items.sort(key=lambda entry: (-entry.priority, -entry.score, entry.failure_id))
    return items if top_k is None else items[:top_k]


# {
#   "責務": {"tag_set_valid": "根本原因の候補の分類が、既定の分類に含まれるか確認する"},
#   "処理": ["既定の分類の集合を作る", "候補の分類がすべて含まれるか返す"],
#   "引数": {"tags": "分類名の一覧"},
#   "戻り値": {"valid": "すべて既定の分類なら True"}
# }
def tag_set_valid(tags: Sequence[str]) -> bool:
    known = set(BASE_TAXONOMY)
    return all(tag in known for tag in tags)
