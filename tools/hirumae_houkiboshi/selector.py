#!/usr/bin/env python3
"""候補手の結果分布と局面の文脈から、リスク方針に沿って 1 手を選ぶ。

証明済みの勝ちを最優先し、証明済みの負けは他に候補が無い時だけ選ぶ。
同点は候補の並び順で先のものを選ぶ（決定的な結果にするため）。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Callable, Optional, Sequence

from distribution import DEFAULT_CVAR_ALPHA, ValueDistribution, risk_metrics
from risk_policy import GameContext, get_policy, score_metrics, select_policy_name

# 証明済みの結果の指定値。
PROVEN_WIN = "win"
PROVEN_LOSS = "loss"
# 分散がこの値以上の候補は、追加探索の候補とする（#308 で実測後に定める）。
EXTRA_SEARCH_VARIANCE = 0.25  # 初期値。実測で決める（#308）


# 点数を同点とみなす差の上限。数値誤差より十分大きく、方針の重みの差より十分小さい値（初期値。#308）。
SCORE_TIE_EPS = 1e-6


class SelectionError(ValueError):
    pass


class SelectionCancelled(Exception):
    pass


# {
#   "責務": {"Candidate": "候補手と、その手を指した後の結果分布、証明結果を保持する"},
#   "処理": ["手の名前が空でないか検査する"],
#   "フィールド": {
#     "move": "手の名前（一意であること）",
#     "distribution": "ValueDistribution を満たす結果分布",
#     "proven": "証明済みの結果（win・loss・None）"
#   },
#   "副作用": "なし（不変オブジェクト）",
#   "エラー": {"SelectionError": "手の名前が空、または証明結果が不正なとき送出される"}
# }
@dataclass(frozen=True)
class Candidate:
    move: str
    distribution: ValueDistribution
    proven: Optional[str] = None

    # {
    #   "責務": {"__post_init__": "手の名前と証明結果を検査する"},
    #   "処理": ["手の名前が空でないか調べる", "証明結果が win・loss・None のいずれかか調べる"],
    #   "エラー": {"SelectionError": "不正なとき送出される"}
    # }
    def __post_init__(self) -> None:
        if not self.move:
            raise SelectionError("手の名前は空にできません")
        if self.proven not in (None, PROVEN_WIN, PROVEN_LOSS):
            raise SelectionError("proven は win・loss・None のいずれかで指定してください")


# {
#   "責務": {"SelectionResult": "選んだ手と、その理由を保持する"},
#   "処理": ["値を保持するだけ"],
#   "フィールド": {
#     "move": "選んだ手",
#     "index": "候補の並びでの番号（0 始まり）",
#     "policy": "使った方針の名前（証明済みの手のときは forced）",
#     "score": "採点の点数（証明済みの手のときは None）",
#     "reason": "選んだ理由（短い文）"
#   },
#   "副作用": "なし（不変オブジェクト）"
# }
@dataclass(frozen=True)
class SelectionResult:
    move: str
    index: int
    policy: str
    score: Optional[float]
    reason: str


# {
#   "責務": {"_check_candidates": "候補と文脈が選択できる形か検査する"},
#   "処理": ["終局局面でないか調べる", "候補が 1 つ以上あるか調べる", "手の名前が重複しないか調べる"],
#   "引数": {"candidates": "候補の列", "context": "局面の文脈"},
#   "エラー": {"SelectionError": "終局・空候補・重複があるとき送出される"}
# }
def _check_candidates(candidates: Sequence[Candidate], context: GameContext) -> None:
    if context.terminal:
        raise SelectionError("終局局面では着手を選べません")
    if len(candidates) == 0:
        raise SelectionError("候補が空です")
    names = [candidate.move for candidate in candidates]
    if len(set(names)) != len(names):
        raise SelectionError("候補の手の名前が重複しています")


# {
#   "責務": {"_check_cancel": "取消要求が出ていないかを確認する"},
#   "処理": ["cancel_check が与えられ真を返したら SelectionCancelled を送出する"],
#   "引数": {"cancel_check": "取消要求の有無を返す関数（省略可）"},
#   "エラー": {"SelectionCancelled": "取消要求があったとき送出される"}
# }
def _check_cancel(cancel_check: Optional[Callable[[], bool]]) -> None:
    if cancel_check is not None and cancel_check():
        raise SelectionCancelled("取消要求により選択を中止しました")


# {
#   "責務": {"score_candidates": "証明済みでない候補を方針で採点し、点数の列を返す"},
#   "処理": ["候補ごとに危険度指標を求める", "方針の重みで点数を求める", "取消要求を候補ごとに確認する"],
#   "引数": {
#     "candidates": "候補の列",
#     "policy_name": "方針の名前",
#     "cancel_check": "取消要求の有無を返す関数（省略可）"
#   },
#   "戻り値": {"scores": "候補と同じ順の点数の列"},
#   "エラー": {"SelectionCancelled": "取消要求があったとき送出される"}
# }
def _score_candidates(
    candidates: Sequence[Candidate],
    policy_name: str,
    cancel_check: Optional[Callable[[], bool]],
) -> list[float]:
    policy = get_policy(policy_name)
    scores: list[float] = []
    for candidate in candidates:
        _check_cancel(cancel_check)
        metrics = risk_metrics(candidate.distribution, DEFAULT_CVAR_ALPHA)
        scores.append(score_metrics(metrics, policy))
    return scores


# {
#   "責務": {"select_move": "候補から 1 手を選び、理由つきで返す"},
#   "処理": [
#     "終局・空候補・重複を検査する",
#     "証明済みの勝ちがあれば、その中で最初の手を選ぶ",
#     "証明済みの負けでない候補が無いときだけ、負けの中で最初の手を選ぶ",
#     "残りを文脈から決めた方針で採点し、最大の点数の手を選ぶ（同点は先の手）"
#   ],
#   "引数": {
#     "candidates": "候補の列",
#     "context": "局面の文脈",
#     "policy_name": "方針の名前（省略時は文脈から決める）",
#     "cancel_check": "取消要求の有無を返す関数（省略可）"
#   },
#   "戻り値": {"result": "SelectionResult"},
#   "エラー": {
#     "SelectionError": "終局・空候補・重複があるとき送出される",
#     "SelectionCancelled": "取消要求があったとき送出される"
#   }
# }
def select_move(
    candidates: Sequence[Candidate],
    context: GameContext,
    policy_name: Optional[str] = None,
    cancel_check: Optional[Callable[[], bool]] = None,
) -> SelectionResult:
    _check_candidates(candidates, context)
    _check_cancel(cancel_check)
    for index, candidate in enumerate(candidates):
        if candidate.proven == PROVEN_WIN:
            return SelectionResult(candidate.move, index, "forced", None, "証明済みの勝ち")
    open_indexes = [i for i, c in enumerate(candidates) if c.proven != PROVEN_LOSS]
    if not open_indexes:
        return SelectionResult(candidates[0].move, 0, "forced", None, "全候補が証明済みの負け")
    name = policy_name if policy_name is not None else select_policy_name(context)
    open_candidates = [candidates[i] for i in open_indexes]
    scores = _score_candidates(open_candidates, name, cancel_check)
    best_position = 0
    for position in range(1, len(scores)):
        # 浮動小数の誤差（傾き付けの数値解など）で同点が入れ替わらないよう、差が SCORE_TIE_EPS 以下なら同点とみなす。
        if scores[position] > scores[best_position] + SCORE_TIE_EPS:
            best_position = position
    chosen = open_indexes[best_position]
    return SelectionResult(
        candidates[chosen].move,
        chosen,
        name,
        scores[best_position],
        f"方針 {name} の最大点",
    )


# {
#   "責務": {"rerank_root": "根の候補を方針の点数の高い順に並べ直す"},
#   "処理": [
#     "証明済みの勝ちを先頭に、証明済みの負けを末尾に置く",
#     "残りを点数の降順に並べる（同点は元の並び順を保つ）"
#   ],
#   "引数": {
#     "candidates": "候補の列",
#     "context": "局面の文脈",
#     "cancel_check": "取消要求の有無を返す関数（省略可）"
#   },
#   "戻り値": {"ranked": "(手の名前, 点数) の列。証明済みの手の点数は None"},
#   "エラー": {"SelectionError": "終局・空候補・重複があるとき送出される"}
# }
def rerank_root(
    candidates: Sequence[Candidate],
    context: GameContext,
    cancel_check: Optional[Callable[[], bool]] = None,
) -> list[tuple[str, Optional[float]]]:
    _check_candidates(candidates, context)
    name = select_policy_name(context)
    wins = [c for c in candidates if c.proven == PROVEN_WIN]
    losses = [c for c in candidates if c.proven == PROVEN_LOSS]
    rest = [c for c in candidates if c.proven is None]
    scores = _score_candidates(rest, name, cancel_check)
    order = sorted(range(len(rest)), key=lambda i: -scores[i])
    ranked: list[tuple[str, Optional[float]]] = [(c.move, None) for c in wins]
    ranked.extend((rest[i].move, scores[i]) for i in order)
    ranked.extend((c.move, None) for c in losses)
    return ranked


# {
#   "責務": {"extra_search_moves": "分散が大きく追加探索すべき候補の手の名前を返す"},
#   "処理": ["証明済みでない候補の分散を求める", "分散が EXTRA_SEARCH_VARIANCE 以上の手を候補の順に集める"],
#   "引数": {"candidates": "候補の列", "variance_threshold": "分散の閾値（既定は EXTRA_SEARCH_VARIANCE）"},
#   "戻り値": {"moves": "追加探索する手の名前の列"}
# }
def extra_search_moves(
    candidates: Sequence[Candidate], variance_threshold: float = EXTRA_SEARCH_VARIANCE
) -> list[str]:
    return [
        c.move
        for c in candidates
        if c.proven is None and c.distribution.variance() >= variance_threshold
    ]


# {
#   "責務": {"flip_candidates": "手番が入れ替わった視点の候補列を作る"},
#   "処理": ["各候補の分布を反転し、証明結果は勝ちと負けを入れ替える"],
#   "引数": {"candidates": "候補の列"},
#   "戻り値": {"flipped": "反転した候補の列"}
# }
def flip_candidates(candidates: Sequence[Candidate]) -> list[Candidate]:
    swap = {PROVEN_WIN: PROVEN_LOSS, PROVEN_LOSS: PROVEN_WIN}
    return [
        Candidate(c.move, c.distribution.flipped(), swap.get(c.proven) if c.proven else None)
        for c in candidates
    ]
