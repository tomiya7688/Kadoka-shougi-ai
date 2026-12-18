# 評価器: 学習済みモデルの提案の合法率と、合法手一覧に対する precision・recall を測る。
# 合法手一覧は評価専用の EvalOracle から得る。学習には使わない。

from __future__ import annotations

from typing import Dict, List

import torch

from .env import EvalOracle
from .model import TadashiPolicy, sample_actions
from .observation import encode_observation
from .vocab import index_to_usi

# 1局面あたりに提案させる回数（既定値。仮の値は #318）
EVAL_SAMPLES_DEFAULT = 256  # 仮の値（#318）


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
#   "責務": {"evaluate": "局面群で提案を抽出し、合法率・precision・recall・種類別の合法率を求める"},
#   "処理": ["局面ごとに合法手一覧を得る（評価専用）", "候補を抽出して一意化する", "合法手との一致から precision と recall を計算する", "種類別の提案と合法数を集計する"],
#   "引数": {"model": "評価する方策モデル", "positions": "評価局面の SFEN の列", "oracle": "評価専用の審判", "device": "計算装置", "samples": "局面あたりの提案回数", "seed": "乱数の種"},
#   "戻り値": {"metrics": "proposal_legal_rate・precision・recall・by_category・positions を含む辞書"},
#   "補足": ["合法手一覧は評価の正解としてのみ使い、学習には渡さない", "正解が空の局面は recall の分母から外す"]
# }
def evaluate(model: TadashiPolicy, positions: List[str], oracle: EvalOracle, device: torch.device, samples: int = EVAL_SAMPLES_DEFAULT, seed: int = 0) -> Dict[str, object]:
    torch.manual_seed(seed)
    total = 0
    legal_total = 0
    precision_sum = 0.0
    recall_sum = 0.0
    recall_count = 0
    by_category: Dict[str, Dict[str, int]] = {
        name: {"proposals": 0, "legal": 0} for name in ("move", "promotion", "drop")
    }
    for sfen in positions:
        legal = oracle.legal_moves(sfen)
        observation = torch.tensor(encode_observation(sfen), dtype=torch.float32, device=device)
        actions, _probs = sample_actions(model, observation, samples)
        proposed = [index_to_usi(int(action)) for action in actions.tolist()]
        unique = set(proposed)
        hits = unique & legal
        for usi in proposed:
            category = category_of(usi)
            by_category[category]["proposals"] += 1
            if usi in legal:
                by_category[category]["legal"] += 1
                legal_total += 1
        total += len(proposed)
        if unique:
            precision_sum += len(hits) / len(unique)
        if legal:
            recall_sum += len(hits) / len(legal)
            recall_count += 1
    rates = {
        name: (values["legal"] / values["proposals"] if values["proposals"] else None)
        for name, values in by_category.items()
    }
    return {
        "positions": len(positions),
        "proposals": total,
        "proposal_legal_rate": legal_total / total if total else 0.0,
        "precision": precision_sum / len(positions) if positions else 0.0,
        "recall": recall_sum / recall_count if recall_count else 0.0,
        "by_category": {name: rates[name] for name in rates},
    }
