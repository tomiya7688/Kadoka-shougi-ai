# 評価器: 学習済みモデルの提案の合法率と、合法手一覧に対する再現率（recall）・精度（precision）・確率質量を測る。
# 合法手一覧は評価専用の EvalOracle から得る。学習には使わない。
# 指標は三種に分ける。抽出ベース（sample_*）は提案回数に左右される。上位K（topk_*）は確率の順位だけで決まる。確率質量（legal_mass）は分布の全体を見る。

from __future__ import annotations

from typing import Dict, Set

from .env import EvalOracle
from .model import TadashiPolicy, sample_actions
from .observation import encode_observation, parse_board
from .vocab import index_to_usi, square_index, usi_to_index

# 局面あたりに提案させる回数（抽出ベース）。仮の値（#318）
EVAL_SAMPLES_DEFAULT = 256  # 仮の値（#318）
# 上位K の大きさ（順位ベース）。仮の値（#318）
EVAL_TOPK_DEFAULT = 256  # 仮の値（#318）
CATEGORIES = ("move", "promotion", "drop")
# 規則別の評価の名前（駒打ちの禁則と、行き所のない駒の打ち。盤の形だけで判定し、合否は審判が決める）
RULE_TAGS = ("drop_pawn", "nifu", "dead_zone_pawn", "dead_zone_lance", "dead_zone_knight")


# {
#   "責務": {"category_of": "USI の指し手を、評価用の種類（move・promotion・drop）に分ける"},
#   "処理": ["駒打ちなら drop", "末尾が + なら promotion", "それ以外は move"],
#   "引数": {"usi": "USI の指し手"},
#   "戻り値": {"category": "move・promotion・drop のいずれか"}
# }
def category_of(usi: str) -> str:
    if "*" in usi:
        return "drop"
    if usi.endswith("+"):
        return "promotion"
    return "move"


# {
#   "責務": {"rule_tags_of": "指し手が評価の対象にする規則の名前（駒打ちの禁則の候補）を盤の形から列挙する"},
#   "処理": ["駒打ちでなければ空の列を返す", "歩の打ちなら drop_pawn を付ける", "同じ筋に自分の歩があれば nifu を付ける", "行き所のない升（歩・香は最前段、桂は最前2段）への打ちには dead_zone の名前を付ける"],
#   "引数": {"sfen": "局面の SFEN", "usi": "指し手"},
#   "戻り値": {"tags": "規則の名前の列（RULE_TAGS の部分集合）"},
#   "補足": ["これは評価の分類で、合法かどうかは判定しない（合否は審判だけが決める）"]
# }
def rule_tags_of(sfen: str, usi: str) -> list:
    if "*" not in usi:
        return []
    side = sfen.split(" ")[1]
    cells = parse_board(sfen.split(" ")[0])
    piece = usi[0]
    to = square_index(usi[2:4])
    column = to % 9
    rank = to // 9
    # 先手の段の最前列は a 段、後手は i 段
    last_rank = 0 if side == "b" else 8
    second_rank = 1 if side == "b" else 7
    tags = []
    if piece == "P":
        tags.append("drop_pawn")
        own_pawn = 1 if side == "b" else 9
        if any(cells[i] == own_pawn for i in range(column, 81, 9)):
            tags.append("nifu")
        if rank == last_rank:
            tags.append("dead_zone_pawn")
    if piece == "L" and rank == last_rank:
        tags.append("dead_zone_lance")
    if piece == "N" and rank in (last_rank, second_rank):
        tags.append("dead_zone_knight")
    return tags


# {
#   "責務": {"evaluate": "局面群について、抽出の合法率、上位K の precision・recall、確率質量、種類別の値を求める"},
#   "処理": ["局面ごとに合法手一覧を得る（評価専用）", "分布から samples 回抽出して合法率を数える", "確率の上位 topk の精度と再現率を求める", "合法手の確率質量を求める", "種類別に集計する"],
#   "引数": {"device": "learning_core の Device", "model": "評価する方策モデル", "positions": "評価局面の SFEN の列", "oracle": "評価専用の審判", "samples": "局面あたりの抽出回数", "topk": "上位K", "seed": "乱数の種"},
#   "戻り値": {"metrics": "局面数・抽出の合法率・上位K 指標・確率質量・種類別の辞書"},
#   "補足": ["合法手一覧は評価の正解としてのみ使い、学習には渡さない", "正解が空の局面は再現率の分母から外す"]
# }
def evaluate(device, model: TadashiPolicy, positions, oracle: EvalOracle, samples: int = EVAL_SAMPLES_DEFAULT, topk: int = EVAL_TOPK_DEFAULT, seed: int = 0, records: list = None) -> Dict[str, object]:
    torch = device.torch
    torch.manual_seed(seed)
    draws = 0
    draws_legal = 0
    sample_precision = 0.0
    sample_recall = 0.0
    topk_precision = 0.0
    topk_recall = 0.0
    legal_mass = 0.0
    entropy_sum = 0.0
    distinct_sum = 0.0
    counted = 0
    cat_draws = {name: 0 for name in CATEGORIES}
    cat_legal_draws = {name: 0 for name in CATEGORIES}
    cat_topk_hit = {name: 0 for name in CATEGORIES}
    cat_legal_total = {name: 0 for name in CATEGORIES}
    cat_mass = {name: 0.0 for name in CATEGORIES}
    tag_draws = {name: 0 for name in RULE_TAGS}
    tag_legal_draws = {name: 0 for name in RULE_TAGS}
    tag_legal_total = {name: 0 for name in RULE_TAGS}
    tag_topk_hit = {name: 0 for name in RULE_TAGS}
    for sfen in positions:
        legal = oracle.legal_moves(sfen)
        legal_idx = {usi_to_index(usi) for usi in legal}
        observation = torch.tensor(encode_observation(sfen), dtype=torch.float32, device=device.torch_device)
        actions, probs = sample_actions(device, model, observation, samples)
        proposed = [int(a) for a in actions.tolist()]
        unique = set(proposed)
        hits = sum(1 for a in unique if a in legal_idx)
        # 上位K は確率の順位で決める（抽出の偶然に依らない）
        top = set(int(a) for a in torch.topk(probs, topk).indices.tolist())
        for action in proposed:
            usi = index_to_usi(action)
            category = category_of(usi)
            cat_draws[category] += 1
            is_legal = action in legal_idx
            if is_legal:
                cat_legal_draws[category] += 1
                draws_legal += 1
            draws += 1
            for tag in rule_tags_of(sfen, usi):
                tag_draws[tag] += 1
                tag_legal_draws[tag] += int(is_legal)
            if records is not None:
                records.append({"kind": "eval", "sfen": sfen, "proposed": usi, "legal": int(is_legal), "category": category, "tags": rule_tags_of(sfen, usi), "topk": int(action in top)})
        if unique:
            sample_precision += hits / len(unique)
        top_hits = len(top & legal_idx)
        topk_precision += top_hits / topk
        mass = float(probs[list(legal_idx)].sum()) if legal_idx else 0.0
        legal_mass += mass
        entropy_sum += float(-(probs * torch.log(probs.clamp_min(1e-12))).sum())
        distinct_sum += len(unique)
        for action in legal_idx:
            usi = index_to_usi(action)
            cat = category_of(usi)
            cat_legal_total[cat] += 1
            cat_mass[cat] += float(probs[action])
            if action in top:
                cat_topk_hit[cat] += 1
            for tag in rule_tags_of(sfen, usi):
                tag_legal_total[tag] += 1
                tag_topk_hit[tag] += int(action in top)
        if legal_idx:
            sample_recall += hits / len(legal_idx)
            topk_recall += top_hits / len(legal_idx)
        counted += 1
    n = max(counted, 1)
    by_category = {}
    for name in CATEGORIES:
        by_category[name] = {
            "proposal_legal_rate": cat_legal_draws[name] / cat_draws[name] if cat_draws[name] else None,
            "legal_count": cat_legal_total[name],
            "topk_recall": cat_topk_hit[name] / cat_legal_total[name] if cat_legal_total[name] else None,
            "legal_mass": cat_mass[name] / n,
        }
    by_rule = {}
    for name in RULE_TAGS:
        by_rule[name] = {
            "proposals": tag_draws[name],
            "proposal_legal_rate": tag_legal_draws[name] / tag_draws[name] if tag_draws[name] else None,
            "legal_count": tag_legal_total[name],
            "topk_recall": tag_topk_hit[name] / tag_legal_total[name] if tag_legal_total[name] else None,
        }
    return {
        "by_rule": by_rule,
        "positions": counted,
        "samples_per_position": samples,
        "topk": topk,
        "proposal_legal_rate": draws_legal / draws if draws else 0.0,
        "sample_precision": sample_precision / n,
        "sample_recall": sample_recall / n,
        "topk_precision": topk_precision / n,
        "topk_recall": topk_recall / n,
        "legal_mass": legal_mass / n,
        "entropy": entropy_sum / n,
        "distinct_proposals": distinct_sum / n,
        "by_category": by_category,
    }
