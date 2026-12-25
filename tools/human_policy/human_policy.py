"""Shougi man Lv1〜Lv4 の Human Policy 向けに、人間棋譜の抽出・棋力帯の割当・対局者単位の分割・一致率の計算を行う。

責務: 人間同士の棋譜だけを選び、着手者本人の棋力から Lv を割り当て、対局者単位で分割し、人間の実際の手との一致率を測る。
依存: 標準ライブラリのみ。
補足: 棋力境界・分割比率・確率の下限は設計で確定していない（仕様不足 #361）。そのため既定値を持たず、呼び出し側が必ず指定する。
"""

from __future__ import annotations

import hashlib
import math
from collections.abc import Iterable, Mapping, Sequence

# Lv の名前。順序は棋力の低い順。
LEVELS = ("lv1", "lv2", "lv3", "lv4")
# 分割の名前。学習・検証・ベンチマークの3つ。
SPLIT_NAMES = ("train", "validation", "benchmark")
# 人間同士の対局として扱う player kind の値。
HUMAN_KIND = "human"


# {
#   "責務": {"_is_real_number": "値が有限の実数（bool を除く）であるかを判定する"},
#   "処理": ["bool を除外する", "int または float であるか確認する", "有限値であるか確認する"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"is_real": "有限の実数なら True"},
#   "エラー": {}
# }
def _is_real_number(value: object) -> bool:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(value)


# {
#   "責務": {"validate_boundaries": "Lv境界の3値が有限の数で狭義の昇順であるかを検査する"},
#   "処理": ["個数が3であるか確認する", "各値が有限の実数であるか確認する", "狭義の昇順であるか確認する"],
#   "引数": {"boundaries": "Lv1/Lv2・Lv2/Lv3・Lv3/Lv4 の境界値（昇順の3個）。値は仕様不足 #361 のため呼び出し側が指定する"},
#   "戻り値": {"boundaries": "検査済みの境界値を float にしたタプル"},
#   "エラー": {"ValueError": "個数・値・順序が不正なとき"}
# }
def validate_boundaries(boundaries: Sequence[float]) -> tuple[float, float, float]:
    values = tuple(boundaries)
    if len(values) != 3:
        raise ValueError("Lv境界は3個（Lv1/Lv2・Lv2/Lv3・Lv3/Lv4）で指定してください（仕様不足 #361）")
    if not all(_is_real_number(value) for value in values):
        raise ValueError("Lv境界は有限の数で指定してください")
    if not values[0] < values[1] < values[2]:
        raise ValueError("Lv境界は狭義の昇順で指定してください")
    return (float(values[0]), float(values[1]), float(values[2]))


# {
#   "責務": {"assign_level": "1つの棋力値を、境界に従って Lv1〜Lv4 のどれかに割り当てる"},
#   "処理": ["棋力値が有限の数か検査する", "境界を検査する", "境界未満の最初の段階を選ぶ（境界値ちょうどは上の Lv）"],
#   "引数": {"rating": "着手者本人の棋力（同じ棋譜の中でも手ごとに異なりうる）", "boundaries": "validate_boundaries と同じ3個の境界値"},
#   "戻り値": {"level": "lv1〜lv4 のいずれか"},
#   "エラー": {"ValueError": "棋力値または境界が不正なとき"}
# }
def assign_level(rating: float, boundaries: Sequence[float]) -> str:
    b1, b2, b3 = validate_boundaries(boundaries)
    if not _is_real_number(rating):
        raise ValueError("rating は有限の数で指定してください")
    if rating < b1:
        return "lv1"
    if rating < b2:
        return "lv2"
    if rating < b3:
        return "lv3"
    return "lv4"


# {
#   "責務": {"rejection_reason": "1局の棋譜を Human Policy の教師に使えない理由を返す。使えるなら None"},
#   "処理": ["対局者2名の情報があるか確認する", "各側が human か確認する（bot・不明は除外）", "駒落ちでないと明示されているか確認する", "着手と各側の棋力・対局者IDがあるか確認する"],
#   "引数": {"game": "players（sente・gote の kind・rating・player_hash）、handicap、moves を持つ1局の辞書"},
#   "戻り値": {"reason": "除外理由の文字列。使える棋譜なら None"},
#   "エラー": {}
# }
def rejection_reason(game: Mapping) -> str | None:
    players = game.get("players")
    if not isinstance(players, Mapping) or "sente" not in players or "gote" not in players:
        return "missing_players"
    for side in ("sente", "gote"):
        info = players[side]
        if not isinstance(info, Mapping):
            return "missing_players"
        kind = info.get("kind")
        if kind == "bot":
            return "bot_player"
        if kind != HUMAN_KIND:
            # 種別が確認できない棋譜は安全側で除外する（人間棋譜だけを教師にするため）。
            return "unknown_player_kind"
        player_hash = info.get("player_hash")
        if not isinstance(player_hash, str) or not player_hash:
            return "player_id_missing"
        if not _is_real_number(info.get("rating")):
            return "rating_missing"
    # 駒落ちは手番の対応が変わるため、駒落ちでないと明示された棋譜だけ使う（仕様不足 #361 の安全側の既定値）。
    if game.get("handicap") is not False:
        return "handicap_or_unknown"
    moves = game.get("moves")
    if not isinstance(moves, list) or not moves:
        return "no_moves"
    return None


# {
#   "責務": {"filter_human_games": "棋譜の一覧から人間同士の棋譜だけを選び、除外理由ごとの件数を数える"},
#   "処理": ["各棋譜に rejection_reason を適用する", "除外しなかった棋譜を残す", "除外理由ごとに件数を数える"],
#   "引数": {"games": "1局を表す辞書の反復可能オブジェクト"},
#   "戻り値": {"accepted": "残した棋譜の一覧", "rejected": "除外理由をキー、件数を値とする辞書"},
#   "エラー": {}
# }
def filter_human_games(games: Iterable[Mapping]) -> tuple[list[dict], dict[str, int]]:
    accepted: list[dict] = []
    rejected: dict[str, int] = {}
    for game in games:
        reason = rejection_reason(game)
        if reason is None:
            accepted.append(dict(game))
        else:
            rejected[reason] = rejected.get(reason, 0) + 1
    return accepted, rejected


# {
#   "責務": {"assign_move_levels": "1局の各着手に、着手者本人の棋力から Lv を割り当てる"},
#   "処理": ["棋譜が使えるか rejection_reason で確認する", "偶数手目は先手、奇数手目は後手を着手者とする", "着手者の棋力から Lv を割り当てる"],
#   "引数": {"game": "filter_human_games を通った1局の辞書", "boundaries": "validate_boundaries と同じ3個の境界値"},
#   "戻り値": {"moves": "ply（0始まり）・level・player_hash・move を持つ辞書の一覧"},
#   "エラー": {"ValueError": "棋譜が使えない、または境界が不正なとき"}
# }
def assign_move_levels(game: Mapping, boundaries: Sequence[float]) -> list[dict]:
    reason = rejection_reason(game)
    if reason is not None:
        raise ValueError(f"この棋譜は Human Policy に使えません: {reason}")
    validate_boundaries(boundaries)
    rows: list[dict] = []
    for ply, move in enumerate(game["moves"]):
        side = "sente" if ply % 2 == 0 else "gote"
        info = game["players"][side]
        rows.append(
            {
                "ply": ply,
                "level": assign_level(info["rating"], boundaries),
                "player_hash": info["player_hash"],
                "move": move,
            }
        )
    return rows


# {
#   "責務": {"assign_player_splits": "対局者IDごとに train・validation・benchmark のどれかを決める"},
#   "処理": ["比率が3分割の名前を全て持ち、合計が1で非負か検査する", "seed と対局者IDから SHA-256 で 0 以上 1 未満の値を作る", "累積比率で分割名を選ぶ"],
#   "引数": {"player_hashes": "対局者IDの反復可能オブジェクト（実名は含めない）", "ratios": "分割名から比率への辞書（既定値なし。仕様不足 #361）", "seed": "分割を固定する文字列"},
#   "戻り値": {"splits": "対局者IDから分割名への辞書"},
#   "エラー": {"ValueError": "比率・seed が不正なとき"}
# }
def assign_player_splits(
    player_hashes: Iterable[str], ratios: Mapping[str, float], seed: str
) -> dict[str, str]:
    if set(ratios) != set(SPLIT_NAMES):
        raise ValueError("ratios は train・validation・benchmark の3つを指定してください（仕様不足 #361）")
    if not all(_is_real_number(ratios[name]) and ratios[name] >= 0 for name in SPLIT_NAMES):
        raise ValueError("ratios は非負の有限の数で指定してください")
    if not math.isclose(sum(ratios[name] for name in SPLIT_NAMES), 1.0, abs_tol=1e-9):
        raise ValueError("ratios の合計は 1 にしてください")
    if not isinstance(seed, str) or not seed:
        raise ValueError("seed は空でない文字列で指定してください")
    bound_train = ratios["train"]
    bound_validation = ratios["train"] + ratios["validation"]
    splits: dict[str, str] = {}
    for player_hash in player_hashes:
        digest = hashlib.sha256(f"{seed}\x00{player_hash}".encode("utf-8")).digest()
        position = int.from_bytes(digest[:8], "big") / 2**64
        if position < bound_train:
            name = "train"
        elif position < bound_validation:
            name = "validation"
        else:
            name = "benchmark"
        splits[player_hash] = name
    return splits


# {
#   "責務": {"assign_game_split": "1局を、両対局者が同じ分割に属する場合だけその分割に割り当てる"},
#   "処理": ["両対局者の分割を引く", "両方が同じ分割なら、その名前を返す", "違う分割なら漏洩を避けるため None を返す"],
#   "引数": {"game": "sente・gote の player_hash を持つ1局の辞書", "player_splits": "対局者IDから分割名への辞書"},
#   "戻り値": {"split": "分割名。両対局者が別の分割、または同じ分割の対局者がいない場合は None"},
#   "エラー": {"ValueError": "対局者IDが player_splits に無いとき"}
# }
def assign_game_split(game: Mapping, player_splits: Mapping[str, str]) -> str | None:
    hashes = (game["players"]["sente"]["player_hash"], game["players"]["gote"]["player_hash"])
    for player_hash in hashes:
        if player_hash not in player_splits:
            raise ValueError("対局者IDが分割表にありません")
    first, second = (player_splits[h] for h in hashes)
    return first if first == second else None


# {
#   "責務": {"find_player_leaks": "同じ対局者が2つ以上の分割に現れていないかを調べる"},
#   "処理": ["（分割名, 対局者ID）の組を集める", "対局者ごとに分割名の種類を数える", "2種類以上ある対局者を返す"],
#   "引数": {"assignments": "（分割名, 対局者ID）の組の反復可能オブジェクト"},
#   "戻り値": {"leaks": "複数の分割に現れた対局者IDの昇順リスト。漏洩が無ければ空"},
#   "エラー": {}
# }
def find_player_leaks(assignments: Iterable[tuple[str, str]]) -> list[str]:
    seen: dict[str, set[str]] = {}
    for split, player_hash in assignments:
        seen.setdefault(player_hash, set()).add(split)
    return sorted(player for player, splits in seen.items() if len(splits) > 1)


# {
#   "責務": {"evaluate_move_predictions": "人間が実際に指した手が、モデルの確率分布で上位に入るかと交差エントロピーを測る"},
#   "処理": ["各局面の確率が合法手に対して有限で非負、合計 1 か検査する", "人間の手が確率表にあるか検査する", "確率の降順（同点は手の文字列順）で順位を決める", "上位 k 件の的中率と -log(確率) の平均を計算する"],
#   "引数": {"records": "probs（手から確率への辞書）と human_move（人間が指した手）を持つ局面の一覧", "prob_floor": "log の発散を避ける確率の下限（仮の値 #361。仕様未確定のため呼び出し側が指定する）", "top_ks": "的中率を測る k の一覧（既定は Issue #361 の Top-1 / Top-3 / Top-5）"},
#   "戻り値": {"metrics": "n・top_k_recall（k をキーとする辞書）・cross_entropy を持つ辞書"},
#   "エラー": {"ValueError": "局面が空、確率が不正、または人間の手が合法手に無いとき"}
# }
def evaluate_move_predictions(
    records: Sequence[Mapping],
    prob_floor: float,
    top_ks: Sequence[int] = (1, 3, 5),
) -> dict:
    if not _is_real_number(prob_floor) or not 0 < prob_floor < 1:
        raise ValueError("prob_floor は 0 より大きく 1 より小さい数で指定してください（仮の値 #361）")
    if not records:
        raise ValueError("評価する局面がありません")
    hits = {k: 0 for k in top_ks}
    total_loss = 0.0
    for record in records:
        probs = record["probs"]
        human_move = record["human_move"]
        if not all(_is_real_number(p) and p >= 0 for p in probs.values()):
            raise ValueError("確率は非負の有限の数で指定してください")
        if not math.isclose(sum(probs.values()), 1.0, abs_tol=1e-6):
            raise ValueError("確率の合計は 1 にしてください")
        if human_move not in probs:
            raise ValueError("人間の手が合法手の確率表にありません")
        ranked = sorted(probs.items(), key=lambda item: (-item[1], item[0]))
        rank = next(i for i, (move, _) in enumerate(ranked) if move == human_move)
        for k in top_ks:
            if rank < k:
                hits[k] += 1
        total_loss += -math.log(max(probs[human_move], prob_floor))
    n = len(records)
    return {
        "n": n,
        "top_k_recall": {k: hits[k] / n for k in top_ks},
        "cross_entropy": total_loss / n,
    }
