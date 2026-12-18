#!/usr/bin/env python3
"""おばけ まるの局所評価（Maru Brain）。候補ごとに素朴な特徴の寄与と合計点、理由の符号を作る。

駒種の価値表を持たない。取った駒の種類による価値差も付けない（Issue #203）。
"""

from __future__ import annotations

import random

from maru_model import (
    MaruConfig,
    MaruPosition,
    Move,
    count_on_board,
    forward_sign,
    move_key,
    on_board,
)

# 寄与を計算する特徴の順序。同点の理由は、この順で先のものを選ぶ。
FEATURE_ORDER = (
    "capture_bonus",
    "promotion_bonus",
    "attack_bonus",
    "forward_bonus",
    "abundance_bias",
    "scarcity_bias",
    "king_pressure_bonus",
    "self_loss_penalty",
    "maru_intuition",
)
# 理由符号の接頭辞（presentation 側がこの符号から発話文を作る）。
REASON_PREFIX = {
    "capture_bonus": "capture",
    "promotion_bonus": "promotion",
    "attack_bonus": "attack",
    "forward_bonus": "forward",
    "king_pressure_bonus": "king_pressure",
    "self_loss_penalty": "self_loss",
    "maru_intuition": "intuition",
}


# {
#   "責務": {"adjacent_squares": "あるマスに隣接する（8方向の）マスの列を返す"},
#   "処理": ["8方向の差分を試し、盤内のマスだけを返す"],
#   "引数": {"square": "中心のマス (筋, 段)"},
#   "戻り値": {"squares": "盤内の隣接マスの配列"}
# }
def adjacent_squares(square: tuple[int, int]) -> list[tuple[int, int]]:
    f, r = square
    out = []
    for df in (-1, 0, 1):
        for dr in (-1, 0, 1):
            if df == 0 and dr == 0:
                continue
            if on_board((f + df, r + dr)):
                out.append((f + df, r + dr))
    return out


# {
#   "責務": {"noise_for": "候補ごとの seed 付き揺らぎを返す。処理順に依らず同じ値になる"},
#   "処理": ["seed・版・局面・手から文字列の seed を作る", "その seed で一様乱数を1つ引く", "振れ幅の千分率を掛ける"],
#   "引数": {
#     "seed": "利用者が指定した seed",
#     "position": "観測した局面",
#     "move": "揺らぎを計算する手",
#     "config": "振れ幅を持つ設定"
#   },
#   "戻り値": {"noise": "-振れ幅 から +振れ幅 の間の実数"},
#   "補足": ["seed の文字列は版と局面を含むため、版や局面が変わると別の揺らぎになる"]
# }
def noise_for(seed: str, position: MaruPosition, move: Move, config: MaruConfig) -> float:
    rng = random.Random(
        f"{seed}|intuition|{config.noise_amplitude_milli}|{position.key()}|{move_key(move)}"
    )
    amplitude = config.noise_amplitude_milli / 1000.0
    return rng.uniform(-amplitude, amplitude)


# {
#   "責務": {"reason_code": "特徴名と駒種から、発話へ渡す安定した理由符号を作る"},
#   "処理": ["abundance_bias は abundance.駒種、scarcity_bias は scarcity.駒種にする", "それ以外は REASON_PREFIX の接頭辞を返す"],
#   "引数": {"name": "特徴名", "piece": "手で動く駒の種類"},
#   "戻り値": {"reason": "理由符号"}
# }
def reason_code(name: str, piece: str) -> str:
    if name == "abundance_bias":
        return f"abundance.{piece}"
    if name == "scarcity_bias":
        return f"scarcity.{piece}"
    return REASON_PREFIX[name]


# {
#   "責務": {"score_candidate": "1つの候補手について、特徴ごとの寄与と合計点、理由符号を作る（Maru Brain）"},
#   "処理": [
#     "取る駒があるか見る（種類は見ない）",
#     "成り、前進、隣接する敵駒、敵玉への接近、盤上の個数の寄与を計算する",
#     "seed 付きの揺らぎを maru_intuition として加える",
#     "最も大きい正の寄与の特徴から理由符号を作る（正の寄与がなければ fallback）"
#   ],
#   "引数": {
#     "position": "観測した局面",
#     "move": "評価する候補手",
#     "seed": "揺らぎに使う seed",
#     "config": "重みと振れ幅を持つ設定"
#   },
#   "戻り値": {
#     "trace": "move・features（特徴名から寄与への辞書）・total・reason・piece を持つ辞書"
#   },
#   "副作用": {},
#   "補足": ["reason は REASON_PREFIX の接頭辞と、必要なら駒種（例: abundance_bias:P）から成る"]
# }
def score_candidate(position: MaruPosition, move: Move, seed: str, config: MaruConfig) -> dict:
    side = position.side_to_move
    enemy = "white" if side == "black" else "black"
    # 手で動く駒の種類（移動は盤上の駒、打ちは持ち駒の種類）。
    if move.source is None:
        piece = move.drop
    else:
        piece = position.cells[move.source][0]
    target_occupant = position.cells.get(move.target)
    capture = target_occupant is not None and target_occupant[1] == enemy
    # 隣接する敵駒と敵玉を、手を指した後の盤で見る（素朴な近さの判定）。
    adjacent_enemy = any(
        sq in position.cells and position.cells[sq][1] == enemy
        for sq in adjacent_squares(move.target)
    )
    enemy_king_near = any(
        sq in position.cells and position.cells[sq] == ("K", enemy)
        for sq in adjacent_squares(move.target)
    )
    # 前進の判定。打ちは前進とみなさない。
    forward = False
    if move.source is not None:
        dy = move.target[1] - move.source[1]
        forward = dy * forward_sign(side) > 0

    features: dict[str, float] = {}
    features["capture_bonus"] = config.capture_bonus if capture else 0.0
    features["promotion_bonus"] = config.promotion_bonus if move.promote else 0.0
    features["attack_bonus"] = config.attack_bonus if adjacent_enemy else 0.0
    features["forward_bonus"] = config.forward_bonus if forward else 0.0
    own_count = count_on_board(position, side, piece)
    features["abundance_bias"] = config.abundance_per_piece * own_count
    features["scarcity_bias"] = config.scarcity_bonus if own_count == 1 else 0.0
    features["king_pressure_bonus"] = config.king_pressure_bonus if enemy_king_near else 0.0
    features["self_loss_penalty"] = (
        config.self_loss_penalty if (adjacent_enemy and not capture) else 0.0
    )
    features["maru_intuition"] = noise_for(seed, position, move, config)

    total = sum(features[name] for name in FEATURE_ORDER)

    # 理由は、正の寄与が最大の特徴から決める。同点は FEATURE_ORDER の先を選ぶ。
    reason = "fallback"
    best = 0.0
    for name in FEATURE_ORDER:
        value = features[name]
        if value > best:
            best = value
            reason = reason_code(name, piece)

    return {
        "move": move_key(move),
        "piece": piece,
        "features": features,
        "total": total,
        "reason": reason,
    }
