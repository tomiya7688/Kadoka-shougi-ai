"""山の上のプロペラスライム（Issue #399）のモデル推論と Raw / Integrated / Full・純粋参照の接続。

合法手の索引・評価器の値・子局面・探索は呼び出し側（Core #217）から受け取る。
"""

from __future__ import annotations

from typing import Callable, List, Mapping, Optional, Sequence, Tuple

import torch
from torch import nn

from .propeller_modes import select_action

# 純粋参照（#317）のうち、着手の選び方で区別する名前（Issue #399）。モデル構成は MBConv + SE で共通。
PURE_EFFICIENTNET_REFERENCES = (
    "pure_efficientnet_policy_v1",
    "pure_efficientnet_value_v1",
    "pure_efficientnet_policy_value_v1",
    "pure_efficientnet_guided_search_v1",
)
# guided search で探索へ渡す方策上位の手の数。仮の値、Issue #399
GUIDED_TOP_K = 8


# {
#   "責務": {"evaluate_position": "1 局面の方策ロジットと価値を推論する"},
#   "処理": ["モデルを eval にしてモデルの device に入力を置く", "勾配なしで推論し、学習状態を戻す"],
#   "引数": {"model": "(logits, value) を返す nn.Module", "features": "平坦な入力"},
#   "戻り値": {"output": "(方策ロジットの 1 次元テンソル, 価値の実数)"}
# }
def evaluate_position(model: nn.Module, features: Sequence[float]) -> Tuple[torch.Tensor, float]:
    device = next(model.parameters()).device
    was_training = model.training
    model.eval()
    try:
        with torch.no_grad():
            logits, value = model(torch.tensor([list(features)], dtype=torch.float32, device=device))
    finally:
        model.train(was_training)
    return logits[0].cpu(), float(value[0])


# {
#   "責務": {"policy_scores": "合法手だけの方策確率を -1〜1 の点にする"},
#   "処理": ["合法手の空と索引の範囲外を拒否する", "合法手のロジットだけで softmax する", "確率 p を 2p - 1 にして評価器の尺度に合わせる"],
#   "引数": {"logits": "方策ロジット", "legal_indices": "合法手の行動の索引"},
#   "戻り値": {"scores": "legal_indices と同じ順の点"},
#   "エラー": {"ValueError": "合法手が空、または索引が範囲外"}
# }
def policy_scores(logits: torch.Tensor, legal_indices: Sequence[int]) -> List[float]:
    if not legal_indices:
        raise ValueError("合法手の候補が空です")
    if any(not 0 <= i < logits.numel() for i in legal_indices):
        raise ValueError("行動の索引が方策の出力の範囲外です")
    probabilities = torch.softmax(logits[list(legal_indices)], dim=0)
    return [2.0 * float(p) - 1.0 for p in probabilities]


# {
#   "責務": {"choose_with_model": "推論結果を使い Raw / Integrated / Full の規則で一手を選ぶ"},
#   "処理": ["推論して合法手の方策の点を作る", "Raw 以外は評価器の値を必須にする", "select_action に渡す"],
#   "引数": {"mode": "raw / integrated / full", "model": "方策・価値モデル", "features": "入力", "legal_indices": "合法手の索引（Core から）", "evaluator_scores": "索引から評価器の値（-1〜1）", "search_scores": "Full の探索の値（#217 から）"},
#   "戻り値": {"index": "選んだ手の索引"},
#   "エラー": {"ValueError": "候補や値の欠落、未知のモード"}
# }
def choose_with_model(
    mode: str,
    model: nn.Module,
    features: Sequence[float],
    legal_indices: Sequence[int],
    evaluator_scores: Optional[Mapping[int, float]] = None,
    search_scores: Optional[Mapping[int, float]] = None,
) -> int:
    logits, _ = evaluate_position(model, features)
    scores = policy_scores(logits, legal_indices)
    if mode.lower() != "raw" and (
        evaluator_scores is None or any(i not in evaluator_scores for i in legal_indices)
    ):
        raise ValueError("Raw 以外には全合法手の評価器の値が必要です")
    values = evaluator_scores or {}
    candidates = [(i, s, float(values.get(i, 0.0))) for i, s in zip(legal_indices, scores)]
    return select_action(mode, candidates, search_scores)


# {
#   "責務": {"choose_pure_reference": "純粋参照の名前に対応する規則で一手を選ぶ（同点は索引が小さい手）"},
#   "処理": [
#     "policy は方策のみ",
#     "value は子局面の価値の符号を反転して比べる（子は相手番のため）",
#     "policy_value は方策の点と反転した子の価値の平均（重みは仮の値、Issue #399）",
#     "guided_search は方策上位 top_k の手だけを search に渡し、返った点で選ぶ"
#   ],
#   "引数": {"name": "PURE_EFFICIENTNET_REFERENCES の名前", "model": "方策・価値モデル", "features": "現局面の入力", "legal_indices": "合法手の索引", "child_features": "索引から着手後の局面の入力を返す関数（value 系で必須）", "search": "索引の列を受けて索引から点（手番側から見た値）を返す関数（guided で必須、#217）", "top_k": "探索へ渡す手の数"},
#   "戻り値": {"index": "選んだ手の索引"},
#   "エラー": {"ValueError": "未知の名前、合法手が空、必要な関数の欠落、top_k が 1 未満"}
# }
def choose_pure_reference(
    name: str,
    model: nn.Module,
    features: Sequence[float],
    legal_indices: Sequence[int],
    child_features: Optional[Callable[[int], Sequence[float]]] = None,
    search: Optional[Callable[[Sequence[int]], Mapping[int, float]]] = None,
    top_k: int = GUIDED_TOP_K,
) -> int:
    if name not in PURE_EFFICIENTNET_REFERENCES:
        raise ValueError(f"純粋参照の名前が未知です: {name}")
    if not legal_indices:
        raise ValueError("合法手の候補が空です")
    scores = {}
    if name != "pure_efficientnet_value_v1":
        logits, _ = evaluate_position(model, features)
        scores = dict(zip(legal_indices, policy_scores(logits, legal_indices)))
    if name in ("pure_efficientnet_value_v1", "pure_efficientnet_policy_value_v1"):
        if child_features is None:
            raise ValueError("価値を使う参照には child_features が必要です")
        values = {i: -evaluate_position(model, child_features(i))[1] for i in legal_indices}
        scores = {i: (scores[i] + v) / 2.0 if i in scores else v for i, v in values.items()}
    elif name == "pure_efficientnet_guided_search_v1":
        if search is None or top_k < 1:
            raise ValueError("guided search には search と 1 以上の top_k が必要です")
        top = sorted(scores, key=lambda i: (-scores[i], i))[:top_k]
        searched = search(top)
        if any(i not in searched for i in top):
            raise ValueError("探索の値が欠けています")
        scores = {i: float(searched[i]) for i in top}
    return min(scores, key=lambda i: (-scores[i], i))
