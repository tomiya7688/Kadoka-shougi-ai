"""賢者メリースライムの Sequence Expert への返却形式（Issue #315・#16 の接続）。

返すもの: policy（合法手の確率）、value、文脈つきの候補、sequence_confidence、重要な過去の局面、
history_sensitive_score（履歴の有無での方策の差）、estimated_gain（追加の文脈・探索で見込める変化量）。
"""

from __future__ import annotations

import json
from dataclasses import asdict, dataclass, field
from typing import Any, Dict, List, Optional, Sequence

import numpy as np

from .search import legal_distribution, uncertainty
from .usi_tokens import move_id_to_usi

SCHEMA = "kadoka.sequence_expert.v1"
TOP_CANDIDATES = 5  # 文脈つき候補の件数。初期値、Issue #315
IMPORTANT_EVENTS = 3  # 重要な過去の局面の件数。初期値、Issue #315


# {
#   "責務": {"SequenceExpertResponse": "Sequence Expert が返す 1 局面ぶんの結果を表す"},
#   "フィールド": {
#     "schema": "kadoka.sequence_expert.v1",
#     "game_id": "対局 ID",
#     "policy": "合法手の {usi, prob} の列（確率の高い順）",
#     "value": "価値（局面の手番から見た -1〜1）",
#     "candidates": "文脈つきの候補の USI 列（上位）",
#     "sequence_confidence": "方策の確かさ（1 から不確かさを引いた値）",
#     "important_events": "重要な過去の局面の番号（評価の変化が大きい順）",
#     "history_sensitive_score": "履歴の有無での方策の差（全履歴と現在盤面だけの方策の総変動距離）",
#     "estimated_gain": "追加の文脈・探索で見込める変化量（history_sensitive_score と同じ定義）"
#   }
# }
@dataclass
class SequenceExpertResponse:
    game_id: str
    policy: List[Dict[str, Any]]
    value: float
    candidates: List[str]
    sequence_confidence: float
    important_events: List[int]
    history_sensitive_score: float
    estimated_gain: float
    schema: str = field(default=SCHEMA)

    # {
    #   "責務": {"to_json": "JSON の文字列にする"},
    #   "処理": ["asdict で辞書にし、キー順を固定して出す"],
    #   "引数": {},
    #   "戻り値": {"text": "JSON 文字列"}
    # }
    def to_json(self) -> str:
        return json.dumps(asdict(self), ensure_ascii=False, sort_keys=True)


# {
#   "責務": {"important_events_from_eval": "評価の変化が大きい局面の番号を上位から返す"},
#   "処理": ["連続する評価の差の絶対値を作る（評価が無い局面は飛ばす）", "差の大きい順に上位を取り、同点は番号の小さい順にする"],
#   "引数": {"eval_cp": "各局面の評価（None は無し）", "count": "返す件数"},
#   "戻り値": {"plies": "局面番号の列"}
# }
def important_events_from_eval(eval_cp: Sequence[Optional[int]], count: int = IMPORTANT_EVENTS) -> List[int]:
    diffs = []
    for i in range(1, len(eval_cp)):
        if eval_cp[i] is not None and eval_cp[i - 1] is not None:
            diffs.append((-abs(int(eval_cp[i]) - int(eval_cp[i - 1])), i))
    diffs.sort()
    return [i for _, i in diffs[:count]]


# {
#   "責務": {"make_expert_response": "全履歴と現在盤面だけの方策から、Expert の返却を作る"},
#   "処理": [
#     "合法手だけで全履歴の分布を作り、policy と candidates を並べる",
#     "現在盤面だけの分布との総変動距離を history_sensitive_score にする",
#     "不確かさから sequence_confidence を作る",
#     "評価の変化から重要な局面を選ぶ"
#   ],
#   "引数": {
#     "game_id": "対局 ID",
#     "legal_ids": "合法手の着手 ID の列",
#     "full_logits": "全履歴の方策ロジット (MOVE_VOCAB,)",
#     "position_logits": "現在盤面だけの方策ロジット (MOVE_VOCAB,)",
#     "value": "価値（局面の手番から見た値）",
#     "eval_cp": "各局面の評価の列（重要な局面の選択に使う）"
#   },
#   "戻り値": {"response": "SequenceExpertResponse"},
#   "エラー": {"ValueError": "合法手が空"}
# }
def make_expert_response(
    game_id: str,
    legal_ids: Sequence[int],
    full_logits: np.ndarray,
    position_logits: np.ndarray,
    value: float,
    eval_cp: Sequence[Optional[int]],
) -> SequenceExpertResponse:
    full = legal_distribution(full_logits, legal_ids)
    position = dict(legal_distribution(position_logits, legal_ids))
    total_variation = 0.5 * sum(abs(p - position[i]) for i, p in full)
    unc = uncertainty(full)
    return SequenceExpertResponse(
        game_id=game_id,
        policy=[{"usi": move_id_to_usi(i), "prob": round(p, 6)} for i, p in full],
        value=float(value),
        candidates=[move_id_to_usi(i) for i, _ in full[:TOP_CANDIDATES]],
        sequence_confidence=round(1.0 - unc, 6),
        important_events=important_events_from_eval(eval_cp),
        history_sensitive_score=round(total_variation, 6),
        estimated_gain=round(total_variation, 6),
    )
