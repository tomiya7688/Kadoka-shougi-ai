"""泉のクリスタルスライムの Raw 着手（探索なし）。ResNet の方策を合法手に制限して最大の手を選ぶ。

設計: doc/ai/CRYSTAL_SLIME_V0.md の「Raw 着手」。探索・定跡・外部エンジンは使わない。
"""

from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, Sequence

import torch

from .action import action_index
from .checkpoint import load_checkpoint
from .features import encode_sfen
from .model import CrystalNet

STOP_REASON = "raw_policy_argmax"


# {
#   "責務": {"RawPlayer": "保存済みの CrystalNet を読み、合法手の中から方策の最大の手を選ぶ"},
#   "フィールド": {"model": "推論用の CrystalNet", "manifest": "読み込んだ系譜の辞書"},
#   "補足": ["Integrated と Full は後続の単位で、この版には無い"]
# }
class RawPlayer:
    # {"責務": {"__init__": "チェックポイントを読み込む"}, "処理": ["load_checkpoint でモデルと系譜を読む"], "引数": {"ckpt_dir": "保存先のディレクトリ"}, "戻り値": []}
    def __init__(self, ckpt_dir: Path) -> None:
        self.model: CrystalNet
        self.manifest: Dict[str, Any]
        self.model, self.manifest = load_checkpoint(ckpt_dir)

    # {
    #   "責務": {"choose": "局面と合法手から Raw の 1 手を選ぶ"},
    #   "処理": [
    #     "合法手が空、または重複がある場合は ValueError にする",
    #     "局面を面にして方策のロジットと WDL を求める",
    #     "合法手の番号のロジットだけを比べ、最大の手を選ぶ（同点は並び順の先頭）",
    #     "勝率から負率を引いた値を評価として返す"
    #   ],
    #   "引数": {"sfen": "局面の SFEN", "legal_usis": "合法手の USI 一覧"},
    #   "戻り値": {"result": "move・stop_reason・value・mode を持つ辞書"}
    # }
    def choose(self, sfen: str, legal_usis: Sequence[str]) -> Dict[str, Any]:
        if not legal_usis:
            raise ValueError("合法手が空です（終局か呼び出し側の誤り）")
        if len(set(legal_usis)) != len(legal_usis):
            raise ValueError("合法手に重複があります")
        indices = torch.tensor([action_index(u) for u in legal_usis], dtype=torch.long)
        x = torch.from_numpy(encode_sfen(sfen)).unsqueeze(0)
        with torch.no_grad():
            policy_logits, wdl_logits = self.model(x)
            scores = policy_logits[0].index_select(0, indices)
            best = int(torch.argmax(scores).item())
            wdl = torch.softmax(wdl_logits[0], dim=0)
        return {
            "move": legal_usis[best],
            "stop_reason": STOP_REASON,
            "value": float(wdl[0].item() - wdl[2].item()),
            "mode": "raw",
        }
