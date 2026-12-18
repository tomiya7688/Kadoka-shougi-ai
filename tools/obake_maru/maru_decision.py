#!/usr/bin/env python3
"""おばけ まるの1手の決定（予算・Fruit Thought・Core 拒否後の再試行）を行う。

判定（合法性）は外部の judge に任せる。発話や presentation は読まない（Issue #203）。
"""

from __future__ import annotations

import random
from typing import Callable, Optional

from maru_brain import score_candidate
from maru_model import (
    ALGORITHM_VERSION,
    CONFIG_VERSION,
    ENGINE_NAME,
    MaruConfig,
    MaruPosition,
    Move,
    apply_move,
    generate_candidates,
    move_key,
)

# 1手の決定が返す停止理由。発話ではなく安定した符号で返す。
STOP_REASONS = (
    "accepted",
    "terminal",
    "no_candidate",
    "cancelled",
    "budget_exhausted",
    "retry_limit",
    "no_legal_proposal",
)


# {
#   "責務": {"MaruRetryState": "同一局面・同一手番の決定サイクル中に Core が拒否した候補を覚える"},
#   "フィールド": {
#     "cycle_key": "現在の決定サイクルを表す局面の key（局面に手番を含む）",
#     "rejected": "拒否された候補手の key の集合"
#   },
#   "補足": ["局面 key が変わったら拒否の記録を空にする（別手番・別局面の再利用を防ぐ）"]
# }
class MaruRetryState:
    def __init__(self) -> None:
        self.cycle_key: Optional[str] = None
        self.rejected: set[str] = set()

    # {
    #   "責務": {"enter": "決定サイクルの局面 key を設定し、変わったときは拒否の記録を空にする"},
    #   "処理": ["key が現在と同じなら何もしない", "違えば拒否の集合を空にして key を入れ替える"],
    #   "引数": {"key": "新しい決定サイクルの局面 key"},
    #   "副作用": {"rejected": "局面が変わったら空にする"}
    # }
    def enter(self, key: str) -> None:
        if key != self.cycle_key:
            self.cycle_key = key
            self.rejected = set()

    # {
    #   "責務": {"reject": "Core に拒否された候補手を、この決定サイクル中の除外集合へ入れる"},
    #   "処理": ["手の key を集合へ追加する"],
    #   "引数": {"key": "拒否された手の key"},
    #   "副作用": {"rejected": "手の key を追加する"}
    # }
    def reject(self, key: str) -> None:
        self.rejected.add(key)


# {
#   "責務": {"validate_config": "設定の値が使える範囲にあるかを検査する（既定値は作らない）"},
#   "処理": [
#     "予算と消費は 0 以上、候補1件の消費は 1 以上であることを見る",
#     "千分率は 0 から 1000 の範囲にあることを見る",
#     "再試行の上限は 0 以上であることを見る"
#   ],
#   "引数": {"config": "検査する設定"},
#   "エラー": {"ValueError": "範囲外の値があるとき"}
# }
def validate_config(config: MaruConfig) -> None:
    if config.budget_steps < 0:
        raise ValueError("budget_steps は 0 以上で指定してください")
    if config.score_step_cost < 1:
        raise ValueError("score_step_cost は 1 以上で指定してください")
    if not 0 <= config.fruit_fire_permille <= 1000:
        raise ValueError("fruit_fire_permille は 0 から 1000 の範囲で指定してください")
    if config.max_retries < 0:
        raise ValueError("max_retries は 0 以上で指定してください")
    if config.noise_amplitude_milli < 0:
        raise ValueError("noise_amplitude_milli は 0 以上で指定してください")


# {
#   "責務": {"fruit_fires": "この局面で Fruit Thought が発火するかを seed から決める（再現可能）"},
#   "処理": ["seed・局面・発火の千分率から乱数の種を作る", "千分率未満なら発火とする"],
#   "引数": {"position": "観測した局面", "seed": "利用者が指定した seed", "config": "発火の千分率を持つ設定"},
#   "戻り値": {"fires": "発火するなら True"}
# }
def fruit_fires(position: MaruPosition, seed: str, config: MaruConfig) -> bool:
    rng = random.Random(f"{seed}|fruit|{config.fruit_fire_permille}|{position.key()}")
    return rng.randrange(1000) < config.fruit_fire_permille


# {
#   "責務": {"spend_fruit": "Fruit Thought を設定の順に実行し、予算から消費する（将棋の情報は使わない）"},
#   "処理": [
#     "設定の順（りんご、なし、比較）に思考を取り出す",
#     "残り予算と思考の消費のうち小さい方を使う",
#     "予算が 0 になったら、残りの思考は行わない"
#   ],
#   "引数": {"config": "思考の消費を持つ設定", "remaining": "残りの予算"},
#   "戻り値": {"events": "思考ごとの記録の配列（thought・cost・used・cut）", "remaining": "消費後の残り予算"},
#   "副作用": {},
#   "補足": ["思考の文言は消費に影響しない（発話は presentation が文言を作る）"]
# }
def spend_fruit(config: MaruConfig, remaining: int) -> tuple[list[dict], int]:
    events: list[dict] = []
    for name, cost in config.fruit_costs:
        if remaining <= 0:
            break
        used = min(cost, remaining)
        remaining -= used
        events.append({"thought": name, "cost": cost, "used": used, "cut": used < cost})
    return events, remaining


# {
#   "責務": {"provenance_of": "決定結果を再現・追跡するための版・seed・局面の記録を作る"},
#   "処理": ["エンジン名、アルゴリズムの版、設定の版、seed、局面 key を辞書にまとめる"],
#   "引数": {"position": "観測した局面", "seed": "利用者が指定した seed"},
#   "戻り値": {"provenance": "由来の辞書"}
# }
def provenance_of(position: MaruPosition, seed: str) -> dict:
    return {
        "engine": ENGINE_NAME,
        "algorithm_version": ALGORITHM_VERSION,
        "config_version": CONFIG_VERSION,
        "seed": seed,
        "position_key": position.key(),
    }


# {
#   "責務": {"decide": "観測局面から、まるの1手を決める。予算・Fruit Thought・Core 拒否後の再試行を含む"},
#   "処理": [
#     "設定を検査し、決定サイクルの記録を局面 key に合わせる",
#     "終局なら terminal で返す",
#     "まるの知識だけで候補を作る。候補が無ければ no_candidate で返す",
#     "seed から Fruit Thought の発火を決め、発火すれば予算から消費する",
#     "残り予算の続く限り候補を1件ずつ評価する。予算が切れたら partial にする",
#     "評価の高い順（同点は生成順）に judge へ提出する",
#     "拒否された候補は除外集合へ入れ、上限回数まで別の候補を試す",
#     "合法と判定された手だけを複製した局面へ適用する"
#   ],
#   "引数": {
#     "position": "観測した局面（書き換えない）",
#     "seed": "seed（文字列）",
#     "judge": "(局面, 手) を受け、合法なら True を返す判定関数（Core の代わり）",
#     "config": "まるの設定",
#     "retry_state": "同一サイクルで拒否済みの候補を持つ状態。None なら新しく作る",
#     "cancel_check": "呼ぶたびに取消なら True を返す関数。None なら取消は無い"
#   },
#   "戻り値": {
#     "result": "stop_reason・decision_status・move・予算の使用量・fruit_events・traces・proposals・rejected_records・provenance・next_position を持つ辞書"
#   },
#   "副作用": {"retry_state": "拒否された候補を追加する"},
#   "エラー": {"ValueError": "設定の値が範囲外のとき"},
#   "補足": [
#     "判定が拒否しても局面は変わらない",
#     "上限到達や予算切れの扱いは、match/runtime 共通方針（Issue #203 の未確定事項）に従い、ここでは move を None にして理由を返す"
#   ]
# }
def decide(
    position: MaruPosition,
    seed: str,
    judge: Callable[[MaruPosition, Move], bool],
    config: MaruConfig = MaruConfig(),
    retry_state: Optional[MaruRetryState] = None,
    cancel_check: Optional[Callable[[], bool]] = None,
) -> dict:
    validate_config(config)
    state = retry_state if retry_state is not None else MaruRetryState()
    state.enter(position.key())
    base = {"provenance": provenance_of(position, seed), "rejected_records": []}

    def finish(
        stop: str,
        decision: str,
        move: Optional[Move],
        remaining: int,
        events: list,
        traces: list,
        proposals: list,
        nxt: Optional[MaruPosition],
    ) -> dict:
        # 結果を1か所で組み立てる。予算の使用量は初期予算との差で求める。
        return {
            **base,
            "stop_reason": stop,
            "decision_status": decision,
            "move": move_key(move) if move is not None else None,
            "budget_used": config.budget_steps - remaining,
            "budget_remaining": remaining,
            "fruit_events": events,
            "traces": traces,
            "proposals": proposals,
            "rejected_records": [p for p in proposals if not p["accepted"]],
            "next_position": nxt,
        }

    if position.terminal:
        return finish("terminal", "complete", None, config.budget_steps, [], [], [], None)

    # まるの知識だけで候補を作る。同じ手が二度出ないように key で重複を除く。
    seen: set[str] = set()
    candidates: list[Move] = []
    for move in generate_candidates(position):
        key = move_key(move)
        if key not in seen:
            seen.add(key)
            candidates.append(move)
    if not candidates:
        return finish("no_candidate", "complete", None, config.budget_steps, [], [], [], None)

    remaining = config.budget_steps
    events: list[dict] = []
    if fruit_fires(position, seed, config):
        events, remaining = spend_fruit(config, remaining)

    # 残り予算の続く限り、候補を生成順に評価する。
    traces: list[dict] = []
    partial = False
    for index, move in enumerate(candidates):
        if cancel_check is not None and cancel_check():
            return finish("cancelled", "partial", None, remaining, events, traces, [], None)
        if remaining < config.score_step_cost:
            partial = True
            break
        remaining -= config.score_step_cost
        trace = score_candidate(position, move, seed, config)
        trace["order"] = index
        traces.append(trace)
    decision = "partial" if partial else "complete"
    if not traces:
        return finish("budget_exhausted", "partial", None, remaining, events, traces, [], None)

    # 評価の高い順に提出する。同点は生成順を優先する。
    by_key = {move_key(m): m for m in candidates}
    ranked = sorted(traces, key=lambda t: (-t["total"], t["order"]))
    proposals: list[dict] = []
    stop = "no_legal_proposal"
    accepted: Optional[Move] = None
    allowed = 1 + config.max_retries
    for trace in ranked:
        key = trace["move"]
        if key in state.rejected:
            continue
        if len(proposals) >= allowed:
            stop = "retry_limit"
            break
        move = by_key[key]
        ok = bool(judge(position, move))
        proposals.append(
            {
                "move": key,
                "accepted": ok,
                "retry_index": len(proposals),
                "category": "" if ok else "illegal",
            }
        )
        if ok:
            accepted = move
            stop = "accepted"
            break
        state.reject(key)
    nxt = apply_move(position, accepted) if accepted is not None else None
    return finish(stop, decision, accepted, remaining, events, traces, proposals, nxt)
