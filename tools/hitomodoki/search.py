"""探索との接続（Issue #315 の search integration）。KV キャッシュの対局セッションと、着手の順序・事前分布・不確かさの判定。

探索ノードごとに全履歴を再計算しないため、対局セッションは 1 手ずつ KV キャッシュを伸ばす。
キャッシュは関数的に更新する（古い状態を壊さない）ので、葉ごとの分岐は同じ状態から別々に進められる。
"""

from __future__ import annotations

import math
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch

from learning_core.device import Device

from .game_record import SIDES, extra_row, side_to_move
from .train import Condition
from .usi_tokens import PAD_ID, START_ID, parse_move_id


# {
#   "責務": {"SequenceSession": "1 局の KV キャッシュを持ち、1 手ずつ進めて方策と価値を返す"},
#   "フィールド": {
#     "model": "学習済みの CausalSequencePV",
#     "cond": "Condition（窓・特徴の選択）",
#     "device": "Device",
#     "cache": "各層の鍵・値と位置。reset で None に戻る",
#     "start_side": "開始の手番",
#     "ply": "ここまでの手数",
#     "side": "今の手番"
#   }
# }
class SequenceSession:
    # {"責務": {"__init__": "セッションを作る"}, "処理": ["モデルと条件を保持し、局を始めない状態にする"], "引数": {"model": "CausalSequencePV", "cond": "Condition", "device": "Device", "simd": "native.SimdStep。None なら torch で計算する"}, "戻り値": []}
    def __init__(self, model: Any, cond: Condition, device: Device, simd: Optional[Any] = None) -> None:
        self.model = model
        self.cond = cond
        self.device = device
        self.simd = simd
        self.model.eval()
        self.cache: Optional[dict] = None
        self.start_side = "black"
        self.ply = 0
        self.side = "black"

    # {
    #   "責務": {"reset": "新しい局を開始局面から始める（キャッシュを捨てる）"},
    #   "処理": ["キャッシュと手数を消す", "開始局面の START トークンを 1 つ進める"],
    #   "引数": {"board": "開始局面の公開盤面", "start_side": "開始の手番", "eval_cp": "開始局面の評価（自分の探索で得た値）。無ければ None"},
    #   "戻り値": {"logits": "(MOVE_VOCAB,) の方策ロジット", "value": "局面の価値（手番から見た -1〜1）"},
    #   "エラー": {"ValueError": "start_side が black・white 以外"}
    # }
    def reset(self, board: List[float], start_side: str = "black", eval_cp: Optional[int] = None) -> Tuple[np.ndarray, float]:
        if start_side not in SIDES:
            raise ValueError(f"start_side は {SIDES} のどれかです: {start_side}")
        self.cache = None
        self.start_side = start_side
        self.ply = 0
        self.side = start_side
        token = START_ID if self.cond.use_moves else PAD_ID
        return self._advance(token, board, None, eval_cp)

    # {
    #   "責務": {"push": "1 手指した局面を追加し、次の方策と価値を返す"},
    #   "処理": ["着手を ID にする（現在盤面だけの条件では PAD を入れる）", "手番と手数を進める", "KV キャッシュを 1 手ぶん伸ばして計算する"],
    #   "引数": {"usi": "指した着手（USI）", "board": "指した後の公開盤面", "clock_ms": "その手の消費時間", "eval_cp": "指した後の評価（自分の探索で得た値）。無ければ None"},
    #   "戻り値": {"logits": "(MOVE_VOCAB,) の方策ロジット", "value": "局面の価値（手番から見た -1〜1）"},
    #   "エラー": {"ValueError": "着手が不正"}
    # }
    def push(self, usi: str, board: List[float], clock_ms: Optional[int] = None, eval_cp: Optional[int] = None) -> Tuple[np.ndarray, float]:
        token = parse_move_id(usi) if self.cond.use_moves else PAD_ID
        self.ply += 1
        self.side = side_to_move(self.start_side, self.ply)
        return self._advance(token, board, clock_ms, eval_cp)

    # {
    #   "責務": {"fork": "同じ局面から分岐したセッションを作る（探索の葉ごと）"},
    #   "処理": ["キャッシュは関数的に更新されるので、鍵・値を共有して手数と手番だけ複製する"],
    #   "引数": {},
    #   "戻り値": {"session": "分岐した SequenceSession。元のセッションは変わらない"}
    # }
    def fork(self) -> "SequenceSession":
        child = SequenceSession(self.model, self.cond, self.device, self.simd)
        child.cache = self.cache
        child.start_side = self.start_side
        child.ply = self.ply
        child.side = self.side
        return child

    # {
    #   "責務": {"_advance": "1 位置を進めてモデルを通す（内部）"},
    #   "処理": ["特徴を作り、モデルの step を呼ぶ", "キャッシュを次の状態にする"],
    #   "引数": {"token": "着手 ID", "board": "公開盤面", "clock_ms": "直前の手の時間", "eval_cp": "評価"},
    #   "戻り値": {"logits": "(MOVE_VOCAB,)", "value": "価値"}
    # }
    def _advance(self, token: int, board: List[float], clock_ms: Optional[int], eval_cp: Optional[int]) -> Tuple[np.ndarray, float]:
        row = extra_row(board, self.side, clock_ms, eval_cp, self.cond.use_clock, self.cond.use_trace)
        if self.simd is not None:
            logits, value, cache = self.simd.step(token, row, self.cache, self.cond.window)
            self.cache = cache
            return logits, value
        with torch.no_grad():
            move = torch.tensor([token], dtype=torch.long, device=self.device.torch_device)
            feat = torch.as_tensor(row[None], device=self.device.torch_device)
            logits, value, cache = self.model.step(move, feat, self.cache, self.cond.window)
        self.cache = cache
        return logits[0].cpu().numpy(), float(value[0].cpu())


# {
#   "責務": {"legal_distribution": "合法手だけの確率分布を、確率の高い順に返す"},
#   "処理": ["合法手の方策ロジットだけで softmax を取る", "確率の高い順に並べ、同点は着手 ID の小さい順にする"],
#   "引数": {"logits": "(MOVE_VOCAB,) の方策ロジット", "legal_ids": "合法手の着手 ID の列"},
#   "戻り値": {"dist": "(着手 ID, 確率) の列。確率の高い順"},
#   "エラー": {"ValueError": "合法手が空（終局や空候補は探索しない）"}
# }
def legal_distribution(logits: np.ndarray, legal_ids: Sequence[int]) -> List[Tuple[int, float]]:
    if len(legal_ids) == 0:
        raise ValueError("合法手が空です（終局または空候補）")
    ids = sorted(set(int(i) for i in legal_ids))
    scores = np.array([float(logits[i]) for i in ids], dtype=np.float64)
    scores = scores - scores.max()
    probs = np.exp(scores) / np.exp(scores).sum()
    pairs = list(zip(ids, probs.tolist()))
    pairs.sort(key=lambda pair: (-pair[1], pair[0]))
    return pairs


# {
#   "責務": {"choose_move": "探索の結果として着手を選ぶ。中止・終局を区別する"},
#   "処理": ["中止の要求があれば、着手を返さず cancelled とする", "合法手が空なら terminal とする", "そうでなければ分布の先頭（同点は ID の小さい方）を返す"],
#   "引数": {"dist": "legal_distribution の結果", "cancelled": "探索の中止要求があるか"},
#   "戻り値": {"status": "ok・cancelled・terminal", "move_id": "着手 ID。ok 以外は None"}
# }
def choose_move(dist: Sequence[Tuple[int, float]], cancelled: bool = False) -> Dict[str, Any]:
    if cancelled:
        return {"status": "cancelled", "move_id": None}
    if len(dist) == 0:
        return {"status": "terminal", "move_id": None}
    return {"status": "ok", "move_id": dist[0][0]}


# {
#   "責務": {"root_prior": "方策と探索の評価を混ぜて、根の事前分布を作る"},
#   "処理": ["方策の対数に、評価の重み付きの値（評価 / temperature）を足す", "合法手だけで softmax を取る", "同点は ID の小さい順にする"],
#   "引数": {
#     "dist": "legal_distribution の結果",
#     "eval_by_id": "着手 ID から探索評価（手番から見た cp）への辞書。無い手は 0 とする",
#     "weight": "評価の重み。0 なら方策だけ。初期値、Issue #315",
#     "temperature": "評価の温度（cp）。初期値、Issue #315"
#   },
#   "戻り値": {"prior": "(着手 ID, 事前確率) の列。確率の高い順"},
#   "エラー": {"ValueError": "temperature が 0 以下、または分布が空"}
# }
def root_prior(dist: Sequence[Tuple[int, float]], eval_by_id: Optional[Dict[int, float]], weight: float = 0.5, temperature: float = 200.0) -> List[Tuple[int, float]]:
    if temperature <= 0:
        raise ValueError("temperature は正の値が必要です")
    if len(dist) == 0:
        raise ValueError("分布が空です")
    evals = eval_by_id or {}
    scores = np.array([math.log(max(p, 1e-12)) + weight * evals.get(i, 0.0) / temperature for i, p in dist])
    scores = scores - scores.max()
    probs = np.exp(scores) / np.exp(scores).sum()
    pairs = [(i, float(q)) for (i, _), q in zip(dist, probs)]
    pairs.sort(key=lambda pair: (-pair[1], pair[0]))
    return pairs


# {
#   "責務": {"uncertainty": "分布のエントロピーを 0〜1 に正規化した不確かさを返す"},
#   "処理": ["確率のエントロピーを log(候補数) で割る", "候補が 1 つ以下なら 0 にする"],
#   "引数": {"dist": "(着手 ID, 確率) の列"},
#   "戻り値": {"uncertainty": "0〜1"}
# }
def uncertainty(dist: Sequence[Tuple[int, float]]) -> float:
    if len(dist) <= 1:
        return 0.0
    entropy = -sum(p * math.log(p) for _, p in dist if p > 0)
    return float(entropy / math.log(len(dist)))


# {
#   "責務": {"should_deepen": "不確かさが閾値を超えたら、より深い探索を勧める"},
#   "処理": ["不確かさが threshold 以上なら真"],
#   "引数": {"value": "uncertainty の結果", "threshold": "閾値。初期値、Issue #315"},
#   "戻り値": {"deepen": "真偽"}
# }
def should_deepen(value: float, threshold: float = 0.8) -> bool:
    return value >= threshold


# {
#   "責務": {"value_for_root": "局面の価値を根の手番の視点に直す"},
#   "処理": ["手番が根と同じなら同じ値、違えば符号を反転する"],
#   "引数": {"value": "局面の価値（その局面の手番から見た値）", "root_side": "根の手番", "node_side": "その局面の手番"},
#   "戻り値": {"value": "根の手番から見た価値"}
# }
def value_for_root(value: float, root_side: str, node_side: str) -> float:
    return value if root_side == node_side else -value
