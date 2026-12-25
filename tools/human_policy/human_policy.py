#!/usr/bin/env python3
"""Shougi man Human Policy v1 の純粋なデータ処理（標準ライブラリのみ）。

人間同士の対局記録（HumanGame 相当の dict）から、次の処理を行う。
- human-vs-human の抽出（AI・bot・未検証の棋譜を除外する）
- 棋力境界による Lv 割り当て（境界は呼び出し側が与える。既定値は持たない）
- 対局者単位の Lv 分割（両対局者が同じ Lv の対局だけを採用する）
- 学習 dataset へ残す項目だけへの絞り込み（対局者識別子を残さない）
- 学習と held-out の対局者重複の検出
- 同一局面の候補手分布に対する Top-k 一致率と交差エントロピー

入力の対局記録の必須項目:
  source, game_id_hash, strength_system, player_strength_sente, player_strength_gote,
  account_kind（{"sente": "human" | ..., "gote": "human" | ...}）, human_verified（bool）,
  moves（list）, result（"sente_win" | "gote_win" | "draw"）, player_key_sente, player_key_gote

player_key_* は対局者の hash で、重複検査にだけ使い、学習 dataset へは残さない。
境界（cuts）は #361 の「Lv1〜Lv4 境界決定」で決めるまで、この module は固定値を持たない。
"""

# {
#   "責務": "Human Policy v1 の抽出・Lv 割り当て・分割・重複検出・評価指標を提供する（モジュール全体）",
#   "処理": ["対局記録を検査する", "human-vs-human を抽出する", "境界で Lv を割り当てる", "対局者単位で分割する", "指標を計算する"],
#   "引数": "なし（公開関数に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "必須項目の欠落・不正な値は ValueError",
#   "補足": ["標準ライブラリのみを使う", "境界の既定値は持たない（#361 の Lv 境界決定待ち）", "棋譜の取得・学習は含まない（#361 の仕様不足を参照）"]
# }
from __future__ import annotations

import math
from typing import Any, Iterable, Mapping

REQUIRED_KEYS = (
    "source",
    "game_id_hash",
    "strength_system",
    "player_strength_sente",
    "player_strength_gote",
    "account_kind",
    "human_verified",
    "moves",
    "result",
    "player_key_sente",
    "player_key_gote",
)
VALID_RESULTS = ("sente_win", "gote_win", "draw")
DATASET_KEYS = (
    "source",
    "game_id_hash",
    "player_strength_sente",
    "player_strength_gote",
    "strength_system",
    "moves",
    "result",
    "human_verified",
)
DEFAULT_TOP_K = (1, 3, 5)


# {
#   "責務": {"validate_game": "1件の対局記録の必須項目と値の型・範囲を検査する"},
#   "処理": ["必須項目の有無を確かめる", "result が既定の値か確かめる", "moves が list か確かめる"],
#   "引数": {"game": "対局記録の dict"},
#   "戻り値": "なし（不正なら例外）",
#   "エラー": "必須項目の欠落・不正な値は ValueError"
# }
def validate_game(game: Mapping[str, Any]) -> None:
    missing = [key for key in REQUIRED_KEYS if key not in game]
    if missing:
        raise ValueError(f"対局記録に必須項目がありません: {missing}")
    if game["result"] not in VALID_RESULTS:
        raise ValueError(f"不正な result: {game['result']!r}")
    if not isinstance(game["moves"], list):
        raise ValueError("moves は list である必要があります")
    if not isinstance(game["human_verified"], bool):
        raise ValueError("human_verified は bool である必要があります")


# {
#   "責務": {"is_human_vs_human": "対局の両側が人間で、人間確認済みの対局かを判定する"},
#   "処理": ["account_kind の sente と gote が両方 human か確かめる", "human_verified が True か確かめる", "欠落は人間とみなさない（安全側）"],
#   "引数": {"game": "検査済みの対局記録"},
#   "戻り値": "human-vs-human なら True、それ以外は False"
# }
def is_human_vs_human(game: Mapping[str, Any]) -> bool:
    kinds = game.get("account_kind") or {}
    return (
        game.get("human_verified") is True
        and kinds.get("sente") == "human"
        and kinds.get("gote") == "human"
    )


# {
#   "責務": {"filter_human_vs_human": "human-vs-human の対局だけを抽出し、除外理由の件数を数える"},
#   "処理": ["各対局を検査する", "is_human_vs_human で採否を決める", "除外件数を理由別に数える"],
#   "引数": {"games": "対局記録の iterable"},
#   "戻り値": "(採用した対局の list, 除外理由別の件数 dict)",
#   "エラー": "不正な対局記録は ValueError"
# }
def filter_human_vs_human(games: Iterable[Mapping[str, Any]]) -> tuple[list[dict], dict[str, int]]:
    kept: list[dict] = []
    excluded = {"not_human_vs_human": 0}
    for game in games:
        validate_game(game)
        if is_human_vs_human(game):
            kept.append(dict(game))
        else:
            excluded["not_human_vs_human"] += 1
    return kept, excluded


# {
#   "責務": {"assign_level": "棋力値を、呼び出し側が与えた境界で Lv 番号（1 始まり）に割り当てる"},
#   "処理": ["棋力が None なら割り当てない", "境界は昇順の list とみなす", "境界以下の数だけ Lv を上げる"],
#   "引数": {"rating": "棋力値（数値または None）", "cuts": "昇順の境界値の list（Lv 数 - 1 個）"},
#   "戻り値": "Lv 番号（1〜len(cuts)+1）、棋力が None の時は None",
#   "エラー": "cuts が昇順でない、または rating が数値でない時は ValueError",
#   "補足": ["境界の値は #361 の境界決定まで持たない", "境界値 cuts は呼び出し側が与える"]
# }
def assign_level(rating: float | None, cuts: list[float]) -> int | None:
    if any(later <= earlier for earlier, later in zip(cuts, cuts[1:])):
        raise ValueError("cuts は狭義の昇順である必要があります")
    if rating is None:
        return None
    if isinstance(rating, bool) or not isinstance(rating, (int, float)):
        raise ValueError(f"rating は数値である必要があります: {rating!r}")
    level = 1
    for cut in cuts:
        if rating >= cut:
            level += 1
    return level


# {
#   "責務": {"split_by_level": "対局者単位で Lv を決め、両対局者が同じ Lv の対局だけを Lv 別 dataset に分ける"},
#   "処理": ["human-vs-human の対局を検査する", "系統（strength_system）ごとの cuts で両対局者の Lv を求める", "Lv が一致した対局を Lv 別に入れる", "不一致・棋力なし・境界なしは除外して理由別に数える"],
#   "引数": {"games": "対局記録の iterable", "cuts_by_system": "系統名 → 昇順の境界 list の dict"},
#   "戻り値": "(Lv 番号 → 対局 list の dict, 除外理由別の件数 dict)",
#   "エラー": "不正な対局記録や cuts_by_system に無い系統は ValueError",
#   "補足": ["異なる系統の棋力は同一尺度として比べない（系統ごとの cuts のみ使う）", "混在対局は4帯混入防止のため採用しない"]
# }
def split_by_level(
    games: Iterable[Mapping[str, Any]],
    cuts_by_system: Mapping[str, list[float]],
) -> tuple[dict[int, list[dict]], dict[str, int]]:
    human, excluded = filter_human_vs_human(games)
    excluded.update({"mixed_level": 0, "no_rating": 0})
    by_level: dict[int, list[dict]] = {}
    for game in human:
        system = game["strength_system"]
        if system not in cuts_by_system:
            raise ValueError(f"境界が未定義の系統です: {system!r}")
        cuts = cuts_by_system[system]
        level_sente = assign_level(game["player_strength_sente"], cuts)
        level_gote = assign_level(game["player_strength_gote"], cuts)
        if level_sente is None or level_gote is None:
            excluded["no_rating"] += 1
        elif level_sente != level_gote:
            excluded["mixed_level"] += 1
        else:
            by_level.setdefault(level_sente, []).append(game)
    return by_level, excluded


# {
#   "責務": {"to_dataset_record": "学習 dataset へ残す項目だけを取り出し、対局者の識別子を捨てる"},
#   "処理": ["DATASET_KEYS の項目だけを残す", "player_key_* は含めない"],
#   "引数": {"game": "検査済みの対局記録"},
#   "戻り値": "学習 dataset 用の dict"
# }
def to_dataset_record(game: Mapping[str, Any]) -> dict[str, Any]:
    return {key: game[key] for key in DATASET_KEYS}


# {
#   "責務": {"player_overlap": "学習側と held-out 側で対局者の重複がある識別子を返す（漏洩検査）"},
#   "処理": ["両側の player_key_sente と player_key_gote を集める", "両側に現れる識別子を返す"],
#   "引数": {"train": "学習側の対局記録 list", "heldout": "held-out 側の対局記録 list"},
#   "戻り値": "重複した対局者識別子の set（空なら漏洩なし）"
# }
def player_overlap(train: Iterable[Mapping[str, Any]], heldout: Iterable[Mapping[str, Any]]) -> set[str]:
    def keys(games: Iterable[Mapping[str, Any]]) -> set[str]:
        found: set[str] = set()
        for game in games:
            found.add(game["player_key_sente"])
            found.add(game["player_key_gote"])
        return found

    return keys(train) & keys(heldout)


# {
#   "責務": {"policy_metrics": "同一局面の候補手分布と人間の実着手から Top-k 一致率と交差エントロピーを計算する"},
#   "処理": ["各標本の確率を大きい順（同点は手の文字列順）に並べる", "実着手が上位 k 件に入る割合を数える", "実着手の -log(p) を平均する"],
#   "引数": {"samples": "{'probs': {手: 確率}, 'actual': 実着手} の list", "ks": "Top-k の k の tuple"},
#   "戻り値": "{'n': 標本数, 'top_k': {k: 割合}, 'cross_entropy': 平均（p=0 の時は inf）}。標本 0 件なら None を入れる",
#   "エラー": "実着手が候補手に無い、確率が 0 未満や合計 0 の時は ValueError",
#   "補足": ["候補手は合法手に限る想定（合法 mask は呼び出し側）", "確率の正規化は行わない（合計が 1 でなくても検査だけする）"]
# }
def policy_metrics(samples: Iterable[Mapping[str, Any]], ks: tuple[int, ...] = DEFAULT_TOP_K) -> dict[str, Any]:
    hits = {k: 0 for k in ks}
    nll_total = 0.0
    n = 0
    for sample in samples:
        probs: Mapping[str, float] = sample["probs"]
        actual = sample["actual"]
        if actual not in probs:
            raise ValueError(f"実着手が候補手にありません: {actual!r}")
        if any(p < 0 for p in probs.values()) or sum(probs.values()) <= 0:
            raise ValueError("確率は 0 以上で、合計が正である必要があります")
        ranked = sorted(probs.items(), key=lambda item: (-item[1], item[0]))
        rank_moves = [move for move, _ in ranked]
        for k in ks:
            if actual in rank_moves[:k]:
                hits[k] += 1
        p_actual = probs[actual]
        nll_total += math.inf if p_actual == 0 else -math.log(p_actual)
        n += 1
    if n == 0:
        return {"n": 0, "top_k": {k: None for k in ks}, "cross_entropy": None}
    return {
        "n": n,
        "top_k": {k: hits[k] / n for k in ks},
        "cross_entropy": nll_total / n,
    }
