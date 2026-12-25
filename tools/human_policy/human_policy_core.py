#!/usr/bin/env python3
"""Shougi man (#361) の人間棋譜前処理と評価指標を提供する純粋関数群。

人間同士の対局だけを残し、棋力帯（Lv）へ割り当て、held-out の人間の手で
方策分布を評価する。外部データ源・学習は含まない。
"""

from __future__ import annotations

import math

# 対局者の種別。"human" 以外（bot・不明を含む）は教師に使わない。
HUMAN_KIND = "human"


# {
#   "責務": {"is_human_vs_human": "対局の両対局者が人間と確認できるか判定する"},
#   "処理": ["先手と後手の種別がどちらも human か確認する", "棋譜 moves が空でないか確認する"],
#   "引数": {"record": "sente_kind・gote_kind・moves を持つ対局記録"},
#   "戻り値": {"accepted": "人間同士で棋譜があれば True"},
#   "エラー": {},
#   "補足": "種別が不明（unknown や欠落）の対局は安全側で除外する"
# }
def is_human_vs_human(record: dict) -> bool:
    if record.get("sente_kind") != HUMAN_KIND or record.get("gote_kind") != HUMAN_KIND:
        return False
    return bool(record.get("moves"))


# {
#   "責務": {"filter_human_games": "人間同士の対局だけを抽出し、除外理由を数える"},
#   "処理": ["各対局を is_human_vs_human で判定する", "除外理由を reason ごとに数える"],
#   "引数": {"records": "対局記録の列"},
#   "戻り値": {"kept": "残した対局の列", "rejected": "除外理由ごとの件数"},
#   "エラー": {},
#   "補足": "除外理由は 'not_human' か 'no_moves' のどちらか"
# }
def filter_human_games(records: list[dict]) -> tuple[list[dict], dict[str, int]]:
    kept: list[dict] = []
    rejected: dict[str, int] = {"not_human": 0, "no_moves": 0}
    for record in records:
        if is_human_vs_human(record):
            kept.append(record)
        elif record.get("sente_kind") == HUMAN_KIND and record.get("gote_kind") == HUMAN_KIND:
            rejected["no_moves"] += 1
        else:
            rejected["not_human"] += 1
    return kept, rejected


# {
#   "責務": {"assign_level": "棋力値を Lv の番号（1始まり）へ割り当てる"},
#   "処理": ["境界値が昇順か検査する", "棋力以下の最初の境界で Lv を決める"],
#   "引数": {"strength": "棋力値（同一 strength_system 内の数値）", "boundaries": "Lv1/Lv2・Lv2/Lv3 などの昇順の境界値（要素数は Lv数-1）"},
#   "戻り値": {"level": "1 から len(boundaries)+1 までの Lv 番号"},
#   "エラー": {"ValueError": "境界が昇順でない、または重複している時"},
#   "補足": "境界は取得後の分布で決めるため既定値を持たない。Lv1 は最も低い棋力帯"
# }
def assign_level(strength: float, boundaries: list[float]) -> int:
    if any(b >= n for b, n in zip(boundaries, boundaries[1:])):
        raise ValueError("boundaries は昇順かつ重複なしで指定してください")
    level = 1
    for boundary in boundaries:
        if strength >= boundary:
            level += 1
    return level


# {
#   "責務": {"same_level_game": "両対局者が同じ Lv に入る対局か判定する"},
#   "処理": ["両対局者の棋力から Lv を求める", "Lv が一致するか比べる"],
#   "引数": {"record": "sente_strength・gote_strength を持つ対局記録", "boundaries": "assign_level と同じ境界値"},
#   "戻り値": {"level": "一致した Lv。一致しない時は None"},
#   "エラー": {"ValueError": "境界が不正な時（assign_level から送出）"},
#   "補足": "両対局者の棋力帯が異なる対局は、どの Lv の教師にもしない（安全側）"
# }
def same_level_game(record: dict, boundaries: list[float]) -> int | None:
    sente = assign_level(float(record["sente_strength"]), boundaries)
    gote = assign_level(float(record["gote_strength"]), boundaries)
    return sente if sente == gote else None


# {
#   "責務": {"topk_accuracy": "held-out の人間の手が方策の上位 k 件に入る割合を返す"},
#   "処理": ["各局面の確率を大きい順に並べる", "人間の手が上位 k 件に含まれるか数える"],
#   "引数": {"policies": "局面ごとの {手: 確率} の列", "targets": "局面ごとの人間の実際の手", "k": "上位件数（1以上）"},
#   "戻り値": {"accuracy": "0〜1 の一致率。局面が 0 件なら 0.0"},
#   "エラー": {"ValueError": "k が 1 未満、または両列の長さが違う時"},
#   "補足": "合法手の mask は呼び出し側が policies に適用済みとする"
# }
def topk_accuracy(policies: list[dict[str, float]], targets: list[str], k: int) -> float:
    if k < 1:
        raise ValueError("k は 1 以上で指定してください")
    if len(policies) != len(targets):
        raise ValueError("policies と targets の長さが一致しません")
    if not targets:
        return 0.0
    hits = 0
    for policy, target in zip(policies, targets):
        ranked = sorted(policy.items(), key=lambda item: (-item[1], item[0]))
        if target in [move for move, _ in ranked[:k]]:
            hits += 1
    return hits / len(targets)


# {
#   "責務": {"mean_cross_entropy": "held-out の人間の手に対する方策の平均交差エントロピーを返す"},
#   "処理": ["人間の手の確率を取り出す", "確率が 0 以下なら微小値で下限を置いて対数を取る", "局面ごとの負の対数尤度を平均する"],
#   "引数": {"policies": "局面ごとの {手: 確率} の列", "targets": "局面ごとの人間の実際の手"},
#   "戻り値": {"loss": "平均交差エントロピー（自然対数）。局面が 0 件なら 0.0"},
#   "エラー": {"ValueError": "両列の長さが違う時"},
#   "補足": "確率 0 の手が正解になった場合は下限 1e-12 で有限値にする。分布の正規化は呼び出し側の責務"
# }
def mean_cross_entropy(policies: list[dict[str, float]], targets: list[str]) -> float:
    if len(policies) != len(targets):
        raise ValueError("policies と targets の長さが一致しません")
    if not targets:
        return 0.0
    total = 0.0
    for policy, target in zip(policies, targets):
        probability = max(policy.get(target, 0.0), 1e-12)
        total += -math.log(probability)
    return total / len(targets)
