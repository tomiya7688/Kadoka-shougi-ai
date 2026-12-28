"""ヒヒル（Issue #402）の Raw / Integrated / Full、参照参加者、レーティングと王者の区分。

合法手・指し手の適用・終局・指し手の番号は Adapter（#217 Core、#397-#401 の action encoding）が、
Full の探索は共有の探索（#397-#401）が与える接続部分。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Any, Callable, Optional, Protocol

import torch

TIERS = ("raw", "integrated", "full")
# 参加者 ID から (モデルの mode, 段階) への対応。登録先（#317 の Registry）への接続は呼び出し側が行う
PARTICIPANTS = {
    "pure_cnn_global_attention_v1": ("hybrid", "raw"),
    "pure_board_attention_v1": ("attention_only", "raw"),
    "pure_local_cnn_v1": ("cnn_only", "raw"),
    "pure_hybrid_attention_policy_value_v1": ("hybrid", "raw"),
    "pure_hybrid_attention_guided_search_v1": ("hybrid", "integrated"),
    "hihiru_cnn_only_v1": ("cnn_only", "full"),
    "hihiru_attention_only_v1": ("attention_only", "full"),
    "hihiru_hybrid_v1": ("hybrid", "full"),
}


# {"責務": {"Adapter": "対局の土台（Core）への接続の口"}, "フィールド": {"legal_moves": "局面の合法手", "play": "手を進めた局面", "encode": "局面を入力行にする", "action_index": "手の方策番号", "terminal_value": "終局なら手番側の価値、そうでなければ None"}}
class Adapter(Protocol):
    legal_moves: Callable[[Any], list]
    play: Callable[[Any, Any], Any]
    encode: Callable[[Any], Any]
    action_index: Callable[[Any, Any], int]
    terminal_value: Callable[[Any], Optional[float]]


# {"責務": {"Decision": "着手と停止理由と固有の記録"}, "フィールド": {"move": "選んだ手（無ければ None）", "stop_reason": "no_legal_moves / cancelled / policy / shallow / search", "trace": "記録の辞書"}}
@dataclass(frozen=True)
class Decision:
    move: Any
    stop_reason: str
    trace: dict = field(default_factory=dict)


# {
#   "責務": {"choose_move": "段階に応じて手を選ぶ"},
#   "処理": ["取消と合法手なしを先に返す", "raw は合法手の中で方策が最大の手を選ぶ（同点は合法手の順で先）", "integrated は方策の上位手を 1 手読みし、方策確率と子局面の価値を混ぜて選ぶ", "full は共有探索に方策確率を渡す"],
#   "引数": {"model": "forward(x) が (logits, value) のモデル", "adapter": "Adapter", "position": "局面", "tier": "raw / integrated / full", "top_k": "integrated で読む手の数", "value_weight": "integrated の価値の重み（0 から 1）", "search": "full の探索。search(position, priors, cancelled) が手を返す", "cancelled": "取消を問い合わせる関数"},
#   "戻り値": {"decision": "Decision"},
#   "エラー": {"ValueError": "tier が不正、または full で search が無い場合"},
#   "補足": ["top_k=8 と value_weight=0.5 は共通の浅い統合が決まるまでの初期値（Issue #402）"]
# }
@torch.no_grad()
def choose_move(model: Any, adapter: Adapter, position: Any, tier: str = "raw", top_k: int = 8,
                value_weight: float = 0.5, search: Optional[Callable] = None,
                cancelled: Callable[[], bool] = lambda: False) -> Decision:
    if tier not in TIERS:
        raise ValueError(f"tier は {TIERS} のいずれかです: {tier}")
    if tier == "full" and search is None:
        raise ValueError("full には共有探索 search が必要です")
    if cancelled():
        return Decision(None, "cancelled")
    moves = list(adapter.legal_moves(position))
    if not moves:
        return Decision(None, "no_legal_moves")
    model.eval()
    logits, _ = model(adapter.encode(position)[None])
    priors = torch.softmax(logits[0, [adapter.action_index(position, m) for m in moves]], dim=0)
    order = sorted(range(len(moves)), key=lambda i: (-float(priors[i]), i))
    if tier == "raw":
        return Decision(moves[order[0]], "policy", {"prior": float(priors[order[0]])})
    if tier == "full":
        move = search(position, {m: float(p) for m, p in zip(moves, priors)}, cancelled)
        return Decision(move, "cancelled" if cancelled() else "search")
    scores = {}
    for i in order[:top_k]:
        if cancelled():
            break
        child = adapter.play(position, moves[i])
        value = adapter.terminal_value(child)
        if value is None:
            value = float(model(adapter.encode(child)[None])[1][0])
        scores[i] = (1 - value_weight) * float(priors[i]) + value_weight * (-value)
        if value <= -1.0:  # 相手の負けが確定する手はその場で選ぶ
            return Decision(moves[i], "shallow", {"mate": True})
    if not scores:
        return Decision(None, "cancelled")
    best = max(scores, key=lambda i: (scores[i], -order.index(i)))
    return Decision(moves[best], "shallow", {"score": scores[best], "evaluated": len(scores)})


# {
#   "責務": {"RatingEntry": "条件ごとの 1 件のレーティング"},
#   "フィールド": {"participant": "参加者 ID", "model_version": "モデルの版", "tier": "段階", "time_control": "持ち時間の条件", "hardware": "装置", "rating": "レーティング", "latency_ms": "batch1 の推論時間"}
# }
@dataclass(frozen=True)
class RatingEntry:
    participant: str
    model_version: str
    tier: str
    time_control: str
    hardware: str
    rating: float
    latency_ms: float


# {
#   "責務": {"champions": "Raw / Full / 効率の王者を分けて選ぶ"},
#   "処理": ["融合（hybrid）の参加者だけを残す", "Raw は raw の最高レーティング", "Full は持ち時間と装置が一致する full の最高", "効率は指定の装置で推論時間が予算内の最高"],
#   "引数": {"entries": "RatingEntry のリスト", "time_control": "持ち時間", "hardware": "装置", "latency_budget_ms": "効率の王者に許す batch1 の推論時間"},
#   "戻り値": {"champions": "{HihiruRawChampion, HihiruFullChampion, HihiruHybridEfficiencyChampion} から RatingEntry か None"},
#   "補足": ["レーティングは装置が違うと比べられないため、Raw も指定の装置に限る"]
# }
def champions(entries: list, time_control: str, hardware: str, latency_budget_ms: float) -> dict:
    hybrid = [e for e in entries if PARTICIPANTS.get(e.participant, ("",))[0] == "hybrid" and e.hardware == hardware]

    # {"責務": {"best": "候補の最高レーティングを返す"}, "処理": ["空なら None、そうでなければ最高を返す"], "引数": {"candidates": "RatingEntry の列"}, "戻り値": {"entry": "RatingEntry か None"}}
    def best(candidates):
        return max(candidates, key=lambda e: e.rating, default=None)

    return {
        "HihiruRawChampion": best([e for e in hybrid if e.tier == "raw" and e.time_control == time_control]),
        "HihiruFullChampion": best([e for e in hybrid if e.tier == "full" and e.time_control == time_control]),
        "HihiruHybridEfficiencyChampion": best([e for e in hybrid if e.time_control == time_control and e.latency_ms <= latency_budget_ms]),
    }
