"""長履歴向けの効率的な系列ミキサーの比較枠（Issue #248）。

標準 attention（softmax、基準）と、計算量を下げる候補を、同じ interface（因果的、(N, T, D) → (N, T, D)）で持つ。
候補は linear attention、chunked attention、memory compression（履歴の要約）、diagonal の recurrent state-space 系。
Technique Manifest の backend だけを差し替えると、同じ学習と計測の手順で比べられる。
Mahjong / Tetris の対局履歴での計測は依存先（#245 の系列モデル基盤と各ゲームの履歴 Adapter）が必要なため、
この版は合成の想起課題（先頭の記号を末尾で問う）で計測する。
"""

from __future__ import annotations

import argparse
import json
import math
import re
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Optional

import torch
import torch.nn.functional as F
from torch import nn

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))

from learning_core.device import resolve_device  # noqa: E402

BACKENDS = ("softmax", "linear", "chunked", "memory", "recurrent")
ID_PATTERN = re.compile(r"^[a-z0-9][a-z0-9_-]*$")
CONFIG_KEYS = ("d_model", "heads", "layers", "chunk_size", "pool_size")
MANIFEST_KEYS = ("id", "version", "kind", "backend", "compatible_games", "required_capabilities", "learning", "config")
# 比較の既定値。候補ごとの差が見えて、かつ CPU で数分以内に終わる大きさ（Issue #248 の計測は依存先の接続後に大きくする）。
DEFAULT_CONFIG = {"d_model": 32, "heads": 4, "layers": 2, "chunk_size": 16, "pool_size": 16}
# 採用判定の精度の許容差。保留データ 512 件の標準誤差は正解率 0.5 のとき約 0.022 なので、約 1 標準誤差を同点とみなす。
ACCURACY_TOLERANCE = 0.02


# {
#   "責務": {"causal_linear_attention": "因果的 linear attention を累積和で計算する（O(T) の状態更新）"},
#   "処理": ["phi(x) = elu(x) + 1 を q と k に掛ける", "k と v の外積を時間方向に累積する", "累積した k の和で正規化する"],
#   "引数": {"q": "(N, H, T, d)", "k": "(N, H, T, d)", "v": "(N, H, T, d)", "eps": "分母の下限"},
#   "戻り値": {"out": "(N, H, T, d)。位置 t は位置 0 から t の値だけで決まる"}
# }
def causal_linear_attention(q: Any, k: Any, v: Any, eps: float = 1e-6) -> Any:
    pq = F.elu(q) + 1.0
    pk = F.elu(k) + 1.0
    kv = torch.cumsum(torch.einsum("nhtd,nhte->nhtde", pk, v), dim=2)
    ksum = torch.cumsum(pk, dim=2)
    num = torch.einsum("nhtd,nhtde->nhte", pq, kv)
    den = torch.einsum("nhtd,nhtd->nht", pq, ksum).unsqueeze(-1)
    return num / (den + eps)


# {
#   "責務": {"chunked_causal_attention": "時系列を長さ chunk_size の区間に分け、区間の中だけで因果的な softmax attention をする"},
#   "処理": ["末尾を 0 で埋めて区間数の倍数にする", "区間ごとに形を変えて SDPA の因果マスクを使う", "埋めた分を捨てる"],
#   "引数": {"q": "(N, H, T, d)", "k": "(N, H, T, d)", "v": "(N, H, T, d)", "chunk_size": "区間の長さ（1 以上）"},
#   "戻り値": {"out": "(N, H, T, d)。区間をまたぐ遠い過去は見ない（計算量は O(T * chunk_size)）"},
#   "補足": ["末尾の埋めは因果性のため先頭側の出力に影響しない"]
# }
def chunked_causal_attention(q: Any, k: Any, v: Any, chunk_size: int) -> Any:
    n, h, t, d = q.shape
    pad = (-t) % chunk_size
    if pad:
        q = F.pad(q, (0, 0, 0, pad))
        k = F.pad(k, (0, 0, 0, pad))
        v = F.pad(v, (0, 0, 0, pad))
    tp = t + pad
    shape = (n, h, tp // chunk_size, chunk_size, d)
    out = F.scaled_dot_product_attention(q.reshape(shape), k.reshape(shape), v.reshape(shape), is_causal=True)
    return out.reshape(n, h, tp, d)[:, :, :t]


# {
#   "責務": {"memory_compressed_attention": "過去の区間を平均で要約し、現在の区間は細かく見る因果的 attention をする"},
#   "処理": [
#     "末尾を埋めて区間に分け、各区間の k と v の平均を要約にする",
#     "区間 i の質問は、区間 j < i の要約（全体で i 個）と、区間 i の中の因果的な過去を見る",
#     "2 種類のスコアを 1 つの softmax にまとめて重み付きの和を取る",
#     "埋めた分を捨てる"
#   ],
#   "引数": {"q": "(N, H, T, d)", "k": "(N, H, T, d)", "v": "(N, H, T, d)", "pool_size": "区間の長さ（1 以上）"},
#   "戻り値": {"out": "(N, H, T, d)。遠い過去は要約だけで見る（計算量は O(T * (T / pool_size + pool_size))）"},
#   "補足": ["要約に入るのは完全に実在する区間だけ。埋めた部分は要約に入らない"]
# }
def memory_compressed_attention(q: Any, k: Any, v: Any, pool_size: int) -> Any:
    n, h, t, d = q.shape
    pad = (-t) % pool_size
    if pad:
        q = F.pad(q, (0, 0, 0, pad))
        k = F.pad(k, (0, 0, 0, pad))
        v = F.pad(v, (0, 0, 0, pad))
    tp = t + pad
    b = tp // pool_size
    qb = q.reshape(n, h, b, pool_size, d)
    kb = k.reshape(n, h, b, pool_size, d)
    vb = v.reshape(n, h, b, pool_size, d)
    sk = kb.mean(dim=3)
    sv = vb.mean(dim=3)
    scale = 1.0 / math.sqrt(d)
    s_sum = torch.einsum("nhbpd,nhjd->nhbpj", qb, sk) * scale
    s_loc = torch.einsum("nhbpd,nhbqd->nhbpq", qb, kb) * scale
    idx = torch.arange(b, device=q.device)
    # 区間 i の質問は、区間 j < i の要約だけを見る（j < i は (j + 1) * pool_size <= 質問の位置 を満たす）。
    allow_sum = idx[None, :] < idx[:, None]
    allow_loc = torch.ones(pool_size, pool_size, dtype=torch.bool, device=q.device).tril()
    s_sum = s_sum.masked_fill(~allow_sum[:, None, :], float("-inf"))
    s_loc = s_loc.masked_fill(~allow_loc, float("-inf"))
    w = torch.softmax(torch.cat([s_sum, s_loc], dim=-1), dim=-1)
    out = torch.einsum("nhbpj,nhjd->nhbpd", w[..., :b], sv) + torch.einsum("nhbpq,nhbqd->nhbpd", w[..., b:], vb)
    return out.reshape(n, h, tp, d)[:, :, :t]


# {
#   "責務": {"DiagonalRecurrentMixer": "チャネルごとに減衰率を持つ因果的な線形再帰（recurrent state-space 系）"},
#   "処理": ["入力を線形に写す", "h_t = a * h_(t-1) + (1 - a) * u_t を時間方向に進める", "ゲートで掛けて出力層へ通す"],
#   "フィールド": {
#     "inp": "入力の線形層",
#     "gate": "ゲートの線形層",
#     "decay_logit": "減衰率のロジット（a = sigmoid の値は 0 と 1 の間）",
#     "out": "出力の線形層"
#   },
#   "補足": ["減衰率の初期値は -2 から 6 まで等間隔に並べ、短い記憶と長い記憶を両方持たせる（a は約 0.12 から約 0.998）"]
# }
class DiagonalRecurrentMixer(nn.Module):
    # {"責務": {"__init__": "層と減衰率の初期値を作る"}, "処理": ["線形層を 3 つ作る", "減衰率のロジットを -2 から 6 まで並べる"], "引数": {"d_model": "埋め込みの幅"}, "戻り値": []}
    def __init__(self, d_model: int) -> None:
        super().__init__()
        self.inp = nn.Linear(d_model, d_model)
        self.gate = nn.Linear(d_model, d_model)
        self.out = nn.Linear(d_model, d_model)
        self.decay_logit = nn.Parameter(torch.linspace(-2.0, 6.0, d_model))

    # {"責務": {"forward": "因果的な再帰を通した系列を返す"}, "処理": ["入力を写して a と (1 - a) で混ぜながら時間方向に進める", "ゲートを掛けて出力層へ通す"], "引数": {"x": "(N, T, d_model)"}, "戻り値": {"y": "(N, T, d_model)"}}
    def forward(self, x: Any) -> Any:
        u = self.inp(x)
        a = torch.sigmoid(self.decay_logit)
        h = torch.zeros_like(u[:, 0])
        states = []
        for step in range(u.shape[1]):
            h = a * h + (1.0 - a) * u[:, step]
            states.append(h)
        y = torch.stack(states, dim=1)
        return self.out(y * torch.sigmoid(self.gate(x)))


# {
#   "責務": {"AttentionMixer": "softmax・linear・chunked・memory の 4 種の backend を 1 つの層で切り替える"},
#   "フィールド": {
#     "backend": "softmax / linear / chunked / memory のいずれか",
#     "heads": "注意ヘッド数",
#     "chunk_size": "chunked の区間長",
#     "pool_size": "memory の区間長",
#     "qkv": "q・k・v をまとめて作る線形層",
#     "out": "出力の線形層"
#   }
# }
class AttentionMixer(nn.Module):
    # {"責務": {"__init__": "層を作り、backend の名前を検査する"}, "処理": ["q・k・v の線形層と出力層を作る", "backend が attention 系か確かめる"], "引数": {"backend": "attention 系の名前", "d_model": "埋め込みの幅", "heads": "注意ヘッド数", "chunk_size": "chunked の区間長", "pool_size": "memory の区間長"}, "戻り値": [], "エラー": {"ValueError": "backend が attention 系でない、または d_model が heads で割り切れない"}}
    def __init__(self, backend: str, d_model: int, heads: int, chunk_size: int, pool_size: int) -> None:
        super().__init__()
        if backend not in ("softmax", "linear", "chunked", "memory"):
            raise ValueError(f"attention 系ではない backend です: {backend}")
        if d_model % heads != 0:
            raise ValueError("d_model は heads で割り切れる必要があります")
        self.backend = backend
        self.heads = heads
        self.chunk_size = chunk_size
        self.pool_size = pool_size
        self.qkv = nn.Linear(d_model, 3 * d_model)
        self.out = nn.Linear(d_model, d_model)

    # {"責務": {"forward": "backend に応じた因果的な系列の混合を返す"}, "処理": ["q・k・v に分けて頭ごとに並べる", "backend の関数を呼ぶ", "頭をまとめて出力層へ通す"], "引数": {"x": "(N, T, d_model)"}, "戻り値": {"y": "(N, T, d_model)"}}
    def forward(self, x: Any) -> Any:
        n, t, dm = x.shape
        dh = dm // self.heads
        q, k, v = self.qkv(x).reshape(n, t, 3, self.heads, dh).permute(2, 0, 3, 1, 4)
        if self.backend == "softmax":
            o = F.scaled_dot_product_attention(q, k, v, is_causal=True)
        elif self.backend == "linear":
            o = causal_linear_attention(q, k, v)
        elif self.backend == "chunked":
            o = chunked_causal_attention(q, k, v, self.chunk_size)
        else:
            o = memory_compressed_attention(q, k, v, self.pool_size)
        return self.out(o.transpose(1, 2).reshape(n, t, dm))


# {
#   "責務": {"TechniqueManifest": "候補の Technique Manifest。backend と設定を記録し、検査する（Preset manifest と同じ項目名）"},
#   "フィールド": {
#     "id": "Technique ID（英小文字・数字・ハイフン・アンダースコア）",
#     "version": "手法の版",
#     "kind": "technique 固定",
#     "backend": "BACKENDS のいずれか",
#     "compatible_games": "対応ゲームの名前（1 件以上）",
#     "required_capabilities": "必要な機能の名前",
#     "learning": "trainable 固定（学習して使う候補）",
#     "config": "CONFIG_KEYS の正の整数"
#   },
#   "補足": ["モデル名へ固定せず、backend の名前で差し替える"]
# }
@dataclass(frozen=True)
class TechniqueManifest:
    id: str
    version: str
    backend: str
    compatible_games: tuple = ("mahjong", "tetris")
    required_capabilities: tuple = ("sequence_history",)
    kind: str = "technique"
    learning: str = "trainable"
    config: dict = field(default_factory=lambda: dict(DEFAULT_CONFIG))

    # {
    #   "責務": {"__post_init__": "全項目を検査し、不備があれば ValueError にする"},
    #   "処理": ["id・backend・kind・learning を検査する", "対応ゲームと必要機能を検査する", "config の項目と値を検査する"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "いずれかの項目が規則に合わない"}
    # }
    def __post_init__(self) -> None:
        if not ID_PATTERN.match(self.id):
            raise ValueError(f"id の形式が不正です: {self.id}")
        if not self.version:
            raise ValueError("version は空にできません")
        if self.backend not in BACKENDS:
            raise ValueError(f"backend が未知です: {self.backend}（{BACKENDS}）")
        if self.kind != "technique":
            raise ValueError("kind は technique だけを受け付けます")
        if self.learning != "trainable":
            raise ValueError("learning は trainable だけを受け付けます")
        if not self.compatible_games or any(not g for g in self.compatible_games):
            raise ValueError("compatible_games は 1 件以上の空でない名前にする必要があります")
        if any(not c for c in self.required_capabilities):
            raise ValueError("required_capabilities に空の名前は使えません")
        unknown = sorted(set(self.config) - set(CONFIG_KEYS))
        if unknown:
            raise ValueError(f"config に未知の項目があります: {unknown}")
        for key in CONFIG_KEYS:
            value = self.config.get(key, DEFAULT_CONFIG[key])
            if not isinstance(value, int) or isinstance(value, bool) or value < 1:
                raise ValueError(f"config.{key} は 1 以上の整数にする必要があります: {value!r}")
        if self.config_value("d_model") % self.config_value("heads") != 0:
            raise ValueError("config.d_model は config.heads で割り切れる必要があります")

    # {
    #   "責務": {"config_value": "設定値を既定値つきで返す"},
    #   "処理": ["config にあれば値を、無ければ DEFAULT_CONFIG の値を返す"],
    #   "引数": {"key": "CONFIG_KEYS の名前"},
    #   "戻り値": {"value": "整数"}
    # }
    def config_value(self, key: str) -> int:
        return int(self.config.get(key, DEFAULT_CONFIG[key]))

    # {
    #   "責務": {"to_dict": "manifest を JSON 用の辞書にする"},
    #   "処理": ["項目を辞書にし、タプルをリストにする", "config は既定値を補った全項目を書く"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_dict(self) -> dict:
        full = {key: self.config_value(key) for key in CONFIG_KEYS}
        return {
            "id": self.id,
            "version": self.version,
            "kind": self.kind,
            "backend": self.backend,
            "compatible_games": list(self.compatible_games),
            "required_capabilities": list(self.required_capabilities),
            "learning": self.learning,
            "config": full,
        }

    # {
    #   "責務": {"from_dict": "辞書から manifest を作る（未知の項目は拒否する）"},
    #   "処理": ["キーの過不足を検査する", "項目を TechniqueManifest に渡して検査する"],
    #   "引数": {"record": "to_dict と同じ形の辞書"},
    #   "戻り値": {"manifest": "TechniqueManifest"},
    #   "エラー": {"ValueError": "キーが不足・過剰、または値が不正"}
    # }
    @classmethod
    def from_dict(cls, record: dict) -> "TechniqueManifest":
        missing = [key for key in MANIFEST_KEYS if key not in record]
        unknown = sorted(set(record) - set(MANIFEST_KEYS))
        if missing or unknown:
            raise ValueError(f"manifest の項目が不正です: 不足 {missing}、未知 {unknown}")
        return cls(
            id=record["id"],
            version=record["version"],
            backend=record["backend"],
            compatible_games=tuple(record["compatible_games"]),
            required_capabilities=tuple(record["required_capabilities"]),
            kind=record["kind"],
            learning=record["learning"],
            config=dict(record["config"]),
        )


# {
#   "責務": {"make_manifest": "backend 名から既定の Technique Manifest を作る"},
#   "処理": ["id を sequence-<backend> にする", "既定の設定で作り、検査する"],
#   "引数": {"backend": "BACKENDS のいずれか", "config": "既定値を上書きする設定（任意）"},
#   "戻り値": {"manifest": "TechniqueManifest"},
#   "エラー": {"ValueError": "backend が未知、または設定が不正"}
# }
def make_manifest(backend: str, config: Optional[dict] = None) -> TechniqueManifest:
    merged = dict(DEFAULT_CONFIG)
    merged.update(config or {})
    return TechniqueManifest(id=f"sequence-{backend}", version="1", backend=backend, config=merged)


# {
#   "責務": {"build_mixer": "manifest の backend に応じた系列ミキサーを作る"},
#   "処理": ["backend が recurrent なら再帰を、それ以外は attention 系の層を作る"],
#   "引数": {"manifest": "TechniqueManifest"},
#   "戻り値": {"mixer": "nn.Module。forward(x) は (N, T, d_model) を返す"}
# }
def build_mixer(manifest: TechniqueManifest) -> nn.Module:
    d = manifest.config_value("d_model")
    if manifest.backend == "recurrent":
        return DiagonalRecurrentMixer(d)
    return AttentionMixer(
        manifest.backend, d, manifest.config_value("heads"), manifest.config_value("chunk_size"), manifest.config_value("pool_size")
    )


# {
#   "責務": {"sinusoidal_positions": "系列長 T の正弦波の位置埋め込みを作る"},
#   "処理": ["偶数の列に sin、奇数の列に cos を入れる"],
#   "引数": {"t": "系列長", "d": "埋め込みの幅", "device": "torch.device"},
#   "戻り値": {"pos": "(T, d)"}
# }
def sinusoidal_positions(t: int, d: int, device: Any) -> Any:
    position = torch.arange(t, device=device, dtype=torch.float32)[:, None]
    div = torch.exp(torch.arange(0, d, 2, device=device, dtype=torch.float32) * (-math.log(10000.0) / d))
    pos = torch.zeros(t, d, device=device)
    pos[:, 0::2] = torch.sin(position * div)
    pos[:, 1::2] = torch.cos(position * div)[:, : pos[:, 1::2].shape[1]]
    return pos


# {
#   "責務": {"RecallModel": "系列の先頭の記号を末尾の問いで答える因果的な分類器（残差ブロック × layers）"},
#   "フィールド": {"embed": "記号の埋め込み（問いの印を含む）", "blocks": "mixer と MLP の残差ブロック列", "head": "語彙への分類層"}
# }
class RecallModel(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["埋め込み・ブロック・分類層を作る"], "引数": {"manifest": "TechniqueManifest", "vocab": "記号の数（問いの印を除く）"}, "戻り値": []}
    def __init__(self, manifest: TechniqueManifest, vocab: int) -> None:
        super().__init__()
        d = manifest.config_value("d_model")
        self.d = d
        self.embed = nn.Embedding(vocab + 1, d)
        self.blocks = nn.ModuleList()
        for _ in range(manifest.config_value("layers")):
            self.blocks.append(
                nn.ModuleDict(
                    {
                        "ln1": nn.LayerNorm(d),
                        "mixer": build_mixer(manifest),
                        "ln2": nn.LayerNorm(d),
                        "mlp": nn.Sequential(nn.Linear(d, 2 * d), nn.GELU(), nn.Linear(2 * d, d)),
                    }
                )
            )
        self.ln_f = nn.LayerNorm(d)
        self.head = nn.Linear(d, vocab)

    # {"責務": {"forward": "末尾の位置から語彙の論理値を返す"}, "処理": ["埋め込みと位置を足す", "各ブロックで mixer と MLP を残差で通す", "末尾の位置を分類層へ通す"], "引数": {"tokens": "(N, T) の整数"}, "戻り値": {"logits": "(N, vocab)"}}
    def forward(self, tokens: Any) -> Any:
        t = tokens.shape[1]
        x = self.embed(tokens) + sinusoidal_positions(t, self.d, tokens.device)
        for block in self.blocks:
            x = x + block["mixer"](block["ln1"](x))
            x = x + block["mlp"](block["ln2"](x))
        return self.head(self.ln_f(x[:, -1]))


# {
#   "責務": {"make_recall_batch": "先頭の記号を末尾で問う想起課題の 1 バッチを作る"},
#   "処理": ["ランダムな記号列を作る", "末尾を問いの印（vocab）にする", "正解は先頭の記号にする"],
#   "引数": {"batch": "件数", "seq_len": "系列長（2 以上）", "vocab": "記号の数", "generator": "乱数生成器（CPU）"},
#   "戻り値": {"tokens": "(batch, seq_len)", "target": "(batch,)"},
#   "エラー": {"ValueError": "seq_len が 2 未満"}
# }
def make_recall_batch(batch: int, seq_len: int, vocab: int, generator: Any) -> tuple:
    if seq_len < 2:
        raise ValueError("seq_len は 2 以上にする必要があります")
    tokens = torch.randint(0, vocab, (batch, seq_len), generator=generator)
    target = tokens[:, 0].clone()
    tokens[:, -1] = vocab
    return tokens, target


# {
#   "責務": {"estimate_intermediate_elements": "1 層の中間テンソルの要素数を理論式で見積もる（VRAM の比較用。実測ではない）"},
#   "処理": [
#     "softmax は N*H*T*T（スコア行列）",
#     "linear は N*H*T*d_h*d_h（k と v の外積の累積）",
#     "chunked は N*H*T'*C（T' は C の倍数に切り上げた長さ）",
#     "memory は N*H*T'*(B+P)（B は区間数、P は区間長、T' = B*P）",
#     "recurrent は N*T*D（時間方向の状態列）"
#   ],
#   "引数": {"manifest": "TechniqueManifest", "seq_len": "系列長 T", "batch": "バッチ件数 N"},
#   "戻り値": {"elements": "中間テンソルの要素数（整数）"},
#   "補足": [
#     "GPU で測る peak_memory_bytes とは別物。パラメータや backward の他の一時領域は含めない",
#     "float32 なら要素数の 4 倍がバイト数の目安になる",
#     "Issue #248 の VRAM の実測は GPU 環境でのみ行えるため、CPU でも比較できるようにこの見積もりを置く"
#   ]
# }
def estimate_intermediate_elements(manifest: TechniqueManifest, seq_len: int, batch: int) -> int:
    t = seq_len
    n = batch
    heads = manifest.config["heads"]
    d_model = manifest.config["d_model"]
    d_head = d_model // heads
    chunk = manifest.config["chunk_size"]
    pool = manifest.config["pool_size"]
    backend = manifest.backend
    if backend == "softmax":
        return n * heads * t * t
    if backend == "linear":
        return n * heads * t * d_head * d_head
    if backend == "chunked":
        padded = -(-t // chunk) * chunk
        return n * heads * padded * chunk
    if backend == "memory":
        blocks = -(-t // pool)
        padded = blocks * pool
        return n * heads * padded * (blocks + pool)
    if backend == "recurrent":
        return n * t * d_model
    raise ValueError(f"未知の backend です: {backend}")


# {
#   "責務": {"measure_backend": "1 候補を想起課題で学習し、精度・安定性・時間・メモリを計測する"},
#   "処理": [
#     "seed を固定してモデルを作る",
#     "steps 回の学習で各ステップの loss と勾配ノルムを記録する",
#     "保留の新しいバッチで精度を測る",
#     "forward と backward の時間を repeats 回測る",
#     "CUDA ならピークのメモリを測る"
#   ],
#   "引数": {
#     "manifest": "TechniqueManifest",
#     "seq_len": "系列長",
#     "vocab": "記号の数",
#     "steps": "学習のステップ数",
#     "batch": "学習のバッチ件数",
#     "eval_batch": "保留の評価件数",
#     "seed": "乱数の seed",
#     "device": "torch.device",
#     "repeats": "時間計測の回数"
#   },
#   "戻り値": {"result": "backend・精度・finite の割合・最大勾配ノルム・loss の先頭と末尾・時間（ms）・ピークメモリ（CPU は None）・中間要素数の見積もり・パラメータ数"},
#   "補足": ["CPU ではメモリを計測せず None を返す。GPU の計測は GPU 環境で行う"]
# }
def measure_backend(
    manifest: TechniqueManifest,
    seq_len: int,
    vocab: int,
    steps: int,
    batch: int,
    eval_batch: int,
    seed: int,
    device: Any,
    repeats: int = 3,
) -> dict:
    torch.manual_seed(seed)
    generator = torch.Generator().manual_seed(seed)
    model = RecallModel(manifest, vocab).to(device)
    optimizer = torch.optim.AdamW(model.parameters(), lr=3e-3)
    losses: list[float] = []
    finite_steps = 0
    max_grad_norm = 0.0
    model.train()
    for _ in range(steps):
        tokens, target = make_recall_batch(batch, seq_len, vocab, generator)
        logits = model(tokens.to(device))
        loss = F.cross_entropy(logits, target.to(device))
        optimizer.zero_grad()
        loss.backward()
        grad_norm = float(torch.nn.utils.clip_grad_norm_(model.parameters(), float("inf")))
        optimizer.step()
        loss_value = float(loss.detach())
        losses.append(loss_value)
        if math.isfinite(loss_value) and math.isfinite(grad_norm):
            finite_steps += 1
            max_grad_norm = max(max_grad_norm, grad_norm)
        else:
            max_grad_norm = float("inf")
    model.eval()
    tokens, target = make_recall_batch(eval_batch, seq_len, vocab, generator)
    with torch.no_grad():
        pred = model(tokens.to(device)).argmax(dim=-1).cpu()
    accuracy = float((pred == target).float().mean())
    timed_tokens, timed_target = make_recall_batch(batch, seq_len, vocab, generator)
    timed_tokens = timed_tokens.to(device)
    timed_target = timed_target.to(device)
    model.train()
    if device.type == "cuda":
        torch.cuda.synchronize(device)
        torch.cuda.reset_peak_memory_stats(device)
    times = []
    for _ in range(repeats):
        start = time.perf_counter()
        loss = F.cross_entropy(model(timed_tokens), timed_target)
        model.zero_grad()
        loss.backward()
        if device.type == "cuda":
            torch.cuda.synchronize(device)
        times.append((time.perf_counter() - start) * 1000.0)
    peak = None
    if device.type == "cuda":
        peak = int(torch.cuda.max_memory_allocated(device))
    window = min(10, steps)
    return {
        "backend": manifest.backend,
        "id": manifest.id,
        "seq_len": seq_len,
        "accuracy": accuracy,
        "chance": 1.0 / vocab,
        "finite_step_ratio": finite_steps / steps if steps else 0.0,
        "max_grad_norm": max_grad_norm,
        "loss_head_mean": sum(losses[:window]) / window if window else None,
        "loss_tail_mean": sum(losses[-window:]) / window if window else None,
        "latency_ms_fwd_bwd": sum(times) / len(times),
        "peak_memory_bytes": peak,
        "estimated_intermediate_elements": estimate_intermediate_elements(manifest, seq_len, batch),
        "param_count": sum(p.numel() for p in model.parameters()),
    }


# {
#   "責務": {"select_backend": "計測結果から採用候補を決める（不安定な候補は除く）"},
#   "処理": [
#     "学習が全ステップ有限の候補だけを対象にする",
#     "最も高い精度から ACCURACY_TOLERANCE 以内の候補を同点とみなす",
#     "同点の中で fwd+bwd の時間が最も短い候補を採る"
#   ],
#   "引数": {"results": "measure_backend の結果の一覧", "tolerance": "同点とみなす精度の差"},
#   "戻り値": {"decision": "selected（採用 backend、無ければ None）・eligible（同点の候補）・excluded_unstable（不安定で除いた候補）"}
# }
def select_backend(results: list, tolerance: float = ACCURACY_TOLERANCE) -> dict:
    stable = [r for r in results if r["finite_step_ratio"] == 1.0]
    unstable = [r["backend"] for r in results if r["finite_step_ratio"] != 1.0]
    if not stable:
        return {"selected": None, "eligible": [], "excluded_unstable": unstable}
    best = max(r["accuracy"] for r in stable)
    eligible = sorted(
        (r for r in stable if r["accuracy"] >= best - tolerance), key=lambda r: (r["latency_ms_fwd_bwd"], r["backend"])
    )
    return {
        "selected": eligible[0]["backend"],
        "eligible": [r["backend"] for r in eligible],
        "excluded_unstable": unstable,
    }


# {
#   "責務": {"main": "コマンド行から候補を計測し、JSON と採用結果を表示する"},
#   "処理": ["引数を読む", "device を決める", "候補ごとに measure_backend を呼ぶ", "select_backend で採用を決め、JSON を出す"],
#   "引数": {"argv": "コマンド行の引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "0"}
# }
def main(argv: Optional[list] = None) -> int:
    parser = argparse.ArgumentParser(description="効率的な系列ミキサーの比較（Issue #248）")
    parser.add_argument("--backends", default=",".join(BACKENDS))
    parser.add_argument("--seq-len", type=int, default=64)
    parser.add_argument("--vocab", type=int, default=8)
    parser.add_argument("--steps", type=int, default=300)
    parser.add_argument("--batch", type=int, default=32)
    parser.add_argument("--eval-batch", type=int, default=512)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--device", default=None, help="auto / cpu / gpu")
    parser.add_argument("--out", default=None, help="結果 JSON の出力先（省略時は標準出力のみ）")
    args = parser.parse_args(argv)
    device = resolve_device(args.device)
    results = []
    for backend in args.backends.split(","):
        manifest = make_manifest(backend.strip())
        results.append(
            measure_backend(
                manifest, args.seq_len, args.vocab, args.steps, args.batch, args.eval_batch, args.seed, device.torch_device
            )
        )
    report = {"device": device.describe(), "results": results, "decision": select_backend(results)}
    text = json.dumps(report, ensure_ascii=False, indent=2)
    if args.out:
        Path(args.out).write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
