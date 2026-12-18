"""因果系列 Transformer（PyTorch）。着手列を 1 トークンずつ読み、各位置で方策（次の着手の分布）と価値を返す。

注意の範囲は因果マスクで決まる。窓の大きさ（window）を変えると、現在局面だけ・直近 N 手・全履歴を同じ重さで比べられる。
KV キャッシュ（step）を持ち、追加された 1 手だけを計算する。全履歴を再計算した結果と一致する。
"""

from __future__ import annotations

import math
from dataclasses import asdict, dataclass
from typing import Any, List, Optional, Tuple

import torch
from torch import nn


# {
#   "責務": {"SequenceSpec": "因果系列モデルの種類と大きさを表す"},
#   "フィールド": {
#     "vocab": "トークン ID の総数（埋め込みの行数）",
#     "policy_dim": "方策の出力次元（着手 ID の総数。vocab の先頭から使う）",
#     "extra_dim": "トークンごとの連続特徴の次元（局面・時間・評価など）",
#     "width": "埋め込み幅。初期値、Issue #315",
#     "depth": "Transformer 層数。初期値、Issue #315",
#     "heads": "注意ヘッド数。初期値、Issue #315",
#     "max_len": "位置埋め込みの最大長。初期値、Issue #315"
#   },
#   "補足": ["width は heads で割り切れる必要がある"]
# }
@dataclass(frozen=True)
class SequenceSpec:
    vocab: int
    policy_dim: int
    extra_dim: int
    width: int = 64  # 初期値、Issue #315
    depth: int = 2  # 初期値、Issue #315
    heads: int = 4  # 初期値、Issue #315
    max_len: int = 512  # 初期値、Issue #315

    # {
    #   "責務": {"to_dict": "JSON 用の辞書にする"},
    #   "処理": ["asdict で辞書にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_dict(self) -> dict:
        return asdict(self)


# {
#   "責務": {"causal_mask": "位置 i が見てよい位置 j（j <= i、窓の内側）を真とする (T, T) の bool 行列を作る"},
#   "処理": ["対角線は必ず真にする（全てを隠す行を作らない）", "window が None なら全履歴、整数なら直近 window 手だけ真にする"],
#   "引数": {
#     "length": "系列長 T",
#     "window": "見てよい直近の手数。None は全履歴、1 は現在の位置だけ",
#     "device": "作る先のデバイス"
#   },
#   "戻り値": {"mask": "(T, T) の bool テンソル"},
#   "エラー": {"ValueError": "length が 1 未満、または window が 1 未満"}
# }
def causal_mask(length: int, window: Optional[int] = None, device: Any = None) -> torch.Tensor:
    if length < 1:
        raise ValueError("系列長は 1 以上が必要です")
    if window is not None and window < 1:
        raise ValueError("窓の大きさは 1 以上が必要です")
    idx = torch.arange(length, device=device)
    diff = idx[:, None] - idx[None, :]
    allowed = diff >= 0
    if window is not None:
        allowed = allowed & (diff < window)
    return allowed


# {
#   "責務": {"_Block": "因果注意と MLP を持つ pre-norm の Transformer 層"},
#   "フィールド": {"ln1": "注意の前の正規化", "qkv": "問い・鍵・値の射影", "proj": "注意の出力の射影", "ln2": "MLP の前の正規化", "mlp": "GELU を挟む 2 層 MLP"}
# }
class _Block(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["射影と MLP を作る"], "引数": {"width": "埋め込み幅", "heads": "注意ヘッド数"}, "戻り値": [], "エラー": {"ValueError": "width が heads で割り切れない"}}
    def __init__(self, width: int, heads: int) -> None:
        super().__init__()
        if width % heads != 0:
            raise ValueError("width は heads で割り切れる必要があります")
        self.heads = heads
        self.dh = width // heads
        self.ln1 = nn.LayerNorm(width)
        self.qkv = nn.Linear(width, 3 * width)
        self.proj = nn.Linear(width, width)
        self.ln2 = nn.LayerNorm(width)
        self.mlp = nn.Sequential(nn.Linear(width, 4 * width), nn.GELU(), nn.Linear(4 * width, width))

    # {
    #   "責務": {"forward": "全系列を一度に通す"},
    #   "処理": ["問い・鍵・値を作る", "許可されていない位置の注意を止める", "注意の結果を残差で足す", "MLP を残差で通す"],
    #   "引数": {"h": "(N, T, W) の系列", "allowed": "(T, T) の bool。真の位置だけ見てよい"},
    #   "戻り値": {"h": "(N, T, W) の系列"}
    # }
    def forward(self, h: Any, allowed: Any) -> Any:
        n, t, w = h.shape
        q, k, v = self.qkv(self.ln1(h)).view(n, t, 3, self.heads, self.dh).permute(2, 0, 3, 1, 4)
        att = (q @ k.transpose(-1, -2)) / math.sqrt(self.dh)
        att = att.masked_fill(~allowed[None, None], float("-inf")).softmax(dim=-1)
        out = (att @ v).transpose(1, 2).reshape(n, t, w)
        h = h + self.proj(out)
        return h + self.mlp(self.ln2(h))

    # {
    #   "責務": {"step": "新しい 1 手の位置だけを計算し、キャッシュを伸ばす"},
    #   "処理": ["新しい位置の問い・鍵・値を作る", "キャッシュの鍵・値に足す", "窓の外の古い鍵・値を捨てる", "注意と MLP を通す"],
    #   "引数": {
    #     "h": "(N, 1, W) の新しい位置",
    #     "cache_kv": "(鍵, 値) か None。鍵・値は (N, heads, S, dh)",
    #     "window": "見てよい直近の手数。None は全履歴"
    #   },
    #   "戻り値": {"h": "(N, 1, W)", "cache_kv": "更新後の (鍵, 値)"}
    # }
    def step(self, h: Any, cache_kv: Any, window: Optional[int]) -> Tuple[Any, Tuple[Any, Any]]:
        n, _, w = h.shape
        q, k, v = self.qkv(self.ln1(h)).view(n, 1, 3, self.heads, self.dh).permute(2, 0, 3, 1, 4)
        if cache_kv is not None:
            k = torch.cat([cache_kv[0], k], dim=2)
            v = torch.cat([cache_kv[1], v], dim=2)
        if window is not None:
            k = k[:, :, -window:]
            v = v[:, :, -window:]
        att = ((q @ k.transpose(-1, -2)) / math.sqrt(self.dh)).softmax(dim=-1)
        out = (att @ v).transpose(1, 2).reshape(n, 1, w)
        h = h + self.proj(out)
        return h + self.mlp(self.ln2(h)), (k, v)


# {
#   "責務": {"CausalSequencePV": "因果 Transformer。トークン列ごとに方策ロジットと価値を返す"},
#   "フィールド": {
#     "tok": "トークン ID の埋め込み",
#     "extra": "連続特徴の射影",
#     "pos": "位置埋め込み",
#     "blocks": "Transformer 層列",
#     "policy": "次の着手のロジット",
#     "value": "局面の価値（-1〜1）"
#   }
# }
class CausalSequencePV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["埋め込み・層・ヘッドを作る"], "引数": {"spec": "SequenceSpec"}, "戻り値": []}
    def __init__(self, spec: SequenceSpec) -> None:
        super().__init__()
        self.spec = spec
        self.tok = nn.Embedding(spec.vocab, spec.width)
        self.extra = nn.Linear(spec.extra_dim, spec.width)
        self.pos = nn.Embedding(spec.max_len, spec.width)
        self.blocks = nn.ModuleList([_Block(spec.width, spec.heads) for _ in range(spec.depth)])
        self.norm = nn.LayerNorm(spec.width)
        self.policy = nn.Linear(spec.width, spec.policy_dim)
        self.value = nn.Sequential(nn.Linear(spec.width, 64), nn.ReLU(), nn.Linear(64, 1), nn.Tanh())

    # {
    #   "責務": {"forward": "全系列を一度に通し、各位置の方策と価値を返す"},
    #   "処理": ["トークン・連続特徴・位置を足す", "因果マスクの下で層を通す", "正規化してヘッドを通す"],
    #   "引数": {
    #     "move_ids": "(N, T) の long。トークン ID",
    #     "extra": "(N, T, extra_dim) の float",
    #     "allowed": "(T, T) の bool。causal_mask で作る"
    #   },
    #   "戻り値": {"logits": "(N, T, policy_dim)", "value": "(N, T)"},
    #   "エラー": {"ValueError": "T が max_len を超える"}
    # }
    def forward(self, move_ids: Any, extra: Any, allowed: Any) -> Tuple[Any, Any]:
        t = move_ids.shape[1]
        if t > self.spec.max_len:
            raise ValueError(f"系列長 {t} が max_len {self.spec.max_len} を超えています")
        positions = torch.arange(t, device=move_ids.device)
        h = self.tok(move_ids) + self.extra(extra) + self.pos(positions)[None]
        for block in self.blocks:
            h = block(h, allowed)
        h = self.norm(h)
        return self.policy(h), self.value(h)[..., 0]

    # {
    #   "責務": {"step": "1 手を追加して、その位置の方策と価値を返す（KV キャッシュ）"},
    #   "処理": ["位置を 1 つ進めて埋め込む", "各層でキャッシュを伸ばして計算する", "方策と価値を返す"],
    #   "引数": {
    #     "move_id": "(N,) の long。追加する着手トークン",
    #     "extra": "(N, extra_dim) の float。追加する位置の連続特徴",
    #     "cache": "前回の step が返した状態。最初は None",
    #     "window": "見てよい直近の手数。None は全履歴"
    #   },
    #   "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)", "cache": "次の step に渡す状態（pos と各層の鍵・値）"},
    #   "エラー": {"ValueError": "位置が max_len を超える"}
    # }
    def step(self, move_id: Any, extra: Any, cache: Optional[dict], window: Optional[int]) -> Tuple[Any, Any, dict]:
        pos = 0 if cache is None else cache["pos"]
        if pos >= self.spec.max_len:
            raise ValueError(f"位置 {pos} が max_len {self.spec.max_len} を超えています")
        layers: List[Any] = [None] * len(self.blocks) if cache is None else cache["layers"]
        p = torch.full_like(move_id, pos)
        h = (self.tok(move_id) + self.extra(extra) + self.pos(p))[:, None, :]
        new_layers = []
        for block, kv in zip(self.blocks, layers):
            h, new_kv = block.step(h, kv, window)
            new_layers.append(new_kv)
        h = self.norm(h)
        return self.policy(h[:, 0]), self.value(h[:, 0])[:, 0], {"pos": pos + 1, "layers": new_layers}


# {
#   "責務": {"build_sequence_model": "SequenceSpec からモデルを作る"},
#   "処理": ["CausalSequencePV を作る"],
#   "引数": {"spec": "SequenceSpec"},
#   "戻り値": {"model": "CausalSequencePV"},
#   "エラー": {"ValueError": "width が heads で割り切れない"}
# }
def build_sequence_model(spec: SequenceSpec) -> CausalSequencePV:
    return CausalSequencePV(spec)
