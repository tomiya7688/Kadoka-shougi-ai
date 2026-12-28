"""魔女ヒヒル（Issue #402）: 局所 CNN と 81 升 Global Attention の融合モデル（PyTorch）。

盤面 (C, 9, 9) を局所 CNN で特徴にし、81 升のトークンへ変換して全升 self-attention で統合する。
比較用に CNN のみ（cnn_only）と Attention のみ（attention_only）を同じ入出力で作れる。
方策は升ごとのトークンから、価値は WDL（勝・分・負）の期待値（勝率 - 敗率）から出す。
"""

from __future__ import annotations

import time
from dataclasses import asdict, dataclass
from typing import Any, Dict, Sequence, Tuple

import torch
from torch import nn
from torch.nn import functional as F

from .models import _ResBlock

MODES = ("hybrid", "cnn_only", "attention_only")
FUSIONS = ("sequential", "residual")
CONTEXTS = ("none", "global_token")
POSITIONS = ("learned", "file_rank", "relative", "none")
BOARD_SIDE = 9
RELATIVE_SPAN = 2 * BOARD_SIDE - 1  # 筋・段の差は -8 から 8 の 17 通り


# {
#   "責務": {"HybridSpec": "ヒヒルの比較条件（局所の深さ・トークン幅・融合・文脈・位置符号）を表す"},
#   "フィールド": {
#     "in_shape": "入力の面 (C, 9, 9)。入力行は C*9*9 個の平坦な値",
#     "policy_dim": "方策の出力次元",
#     "mode": "hybrid（CNN と Attention）/ cnn_only（Attention を使わない）/ attention_only（CNN を使わない）",
#     "cnn_blocks": "Attention の前に置く残差ブロック数（局所の成熟度の sweep 軸）。attention_only では使わない",
#     "dim": "トークン幅 D。CNN のチャンネル数と Attention の幅を兼ねる",
#     "attn_layers": "Attention 層数。cnn_only では使わない",
#     "heads": "Attention のヘッド数。dim の約数",
#     "fusion": "sequential（CNN → Attention → ヘッド）/ residual（エンコーダ出力に CNN トークンを足してからヘッド）",
#     "context": "none（盤面升のみ）/ global_token（学習する文脈トークンを先頭に置く。cnn_only では使わない）",
#     "pos": "learned（81 升の学習埋め込み）/ file_rank（筋と段の埋め込みの和）/ relative（升の組ごとの相対位置バイアスを注意に足す。全層で共有し、ヘッドごとに持つ）/ none（対照）"
#   },
#   "補足": [
#     "既定値は初期値で、実測に基づく調整は Issue #402 で行う",
#     "持駒の入力形式は共有 feature schema（#397-#401 と調整中）が未確定のため、この版では盤面面だけを使う",
#     "relative は注意の全層で同じバイアス表を使う（層ごとの表は未実装）。使う場合は attention の mode のみ有効",
#     "C（interleaved）融合は未実装。依存: 共有 feature schema と学習実行（#428）"
#   ]
# }
@dataclass(frozen=True)
class HybridSpec:
    in_shape: Tuple[int, int, int]
    policy_dim: int
    mode: str = "hybrid"
    cnn_blocks: int = 4  # 初期値、Issue #402（Local maturity sweep で 2/4/6/10 を比較）
    dim: int = 192  # 初期値、Issue #402（2 層 192D を基準）
    attn_layers: int = 2  # 初期値、Issue #402（Attention budget の基準）
    heads: int = 4  # 初期値、Issue #402（192 は 4・6・8 で割り切れる）
    fusion: str = "sequential"
    context: str = "none"
    pos: str = "learned"

    # {
    #   "責務": {"__post_init__": "設定値の組み合わせを検査する"},
    #   "処理": ["盤が 9x9 か確かめる", "列挙値と数値の範囲を確かめる", "dim が heads で割り切れるか確かめる"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "盤が 9x9 でない、列挙外の値、範囲外、dim が heads で割り切れない"}
    # }
    def __post_init__(self) -> None:
        if tuple(self.in_shape[1:]) != (BOARD_SIDE, BOARD_SIDE):
            raise ValueError(f"盤は 9x9 である必要があります: {self.in_shape}")
        for name, value, allowed in (
            ("mode", self.mode, MODES),
            ("fusion", self.fusion, FUSIONS),
            ("context", self.context, CONTEXTS),
            ("pos", self.pos, POSITIONS),
        ):
            if value not in allowed:
                raise ValueError(f"{name} は {allowed} のいずれかです: {value}")
        if self.cnn_blocks < 0 or self.attn_layers < 0 or self.dim <= 0 or self.heads <= 0:
            raise ValueError("cnn_blocks・attn_layers は 0 以上、dim・heads は正の数である必要があります")
        if self.mode != "cnn_only" and self.dim % self.heads != 0:
            raise ValueError("dim は heads で割り切れる必要があります")

    # {"責務": {"to_dict": "JSON 用の辞書にする"}, "処理": ["asdict で辞書化し in_shape をリストにする"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> dict:
        d = asdict(self)
        d["in_shape"] = list(self.in_shape)
        return d


# {
#   "責務": {"LocalBoardCNN": "盤面面を残差 CNN で局所特徴にする。9x9 を保つ"},
#   "フィールド": {"stem": "入力の 3x3 畳み込み", "blocks": "残差ブロック列"}
# }
class LocalBoardCNN(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["入力の畳み込みを作る", "残差ブロックを cnn_blocks 個並べる"], "引数": {"in_channels": "入力の面の数", "spec": "HybridSpec"}, "戻り値": []}
    def __init__(self, in_channels: int, spec: HybridSpec) -> None:
        super().__init__()
        self.stem = nn.Sequential(nn.Conv2d(in_channels, spec.dim, 3, padding=1, bias=False), nn.BatchNorm2d(spec.dim), nn.ReLU())
        self.blocks = nn.Sequential(*[_ResBlock(spec.dim) for _ in range(spec.cnn_blocks)])

    # {"責務": {"forward": "盤面面を局所特徴の面にする"}, "処理": ["stem を通す", "残差ブロックを順に通す"], "引数": {"planes": "(N, C, 9, 9)"}, "戻り値": {"feature": "(N, dim, 9, 9)"}}
    def forward(self, planes: Any) -> Any:
        return self.blocks(self.stem(planes))


# {
#   "責務": {"BoardTokenizer": "81 升のトークンに位置符号を足す"},
#   "フィールド": {"pos": "学習位置埋め込み（learned のとき）", "file_emb": "筋の埋め込み（file_rank のとき）", "rank_emb": "段の埋め込み（file_rank のとき）"}
# }
class BoardTokenizer(nn.Module):
    # {"責務": {"__init__": "位置符号の層を作る"}, "処理": ["pos の種類に応じて学習埋め込みか筋と段の埋め込みを作る"], "引数": {"dim": "トークン幅", "pos": "位置符号の種類"}, "戻り値": []}
    def __init__(self, dim: int, pos: str) -> None:
        super().__init__()
        self.pos_kind = pos
        if pos == "learned":
            self.pos = nn.Parameter(torch.zeros(1, BOARD_SIDE * BOARD_SIDE, dim))
            nn.init.normal_(self.pos, std=0.02)
        elif pos == "file_rank":
            index = torch.arange(BOARD_SIDE * BOARD_SIDE)
            self.register_buffer("file_idx", index % BOARD_SIDE)
            self.register_buffer("rank_idx", index // BOARD_SIDE)
            self.file_emb = nn.Embedding(BOARD_SIDE, dim)
            self.rank_emb = nn.Embedding(BOARD_SIDE, dim)

    # {"責務": {"forward": "トークン列に位置符号を足す"}, "処理": ["pos が none なら何もしない", "learned なら学習埋め込みを足す", "file_rank なら筋と段の埋め込みを足す"], "引数": {"tokens": "(N, 81, dim)"}, "戻り値": {"tokens": "(N, 81, dim)"}}
    def forward(self, tokens: Any) -> Any:
        if self.pos_kind == "learned":
            return tokens + self.pos
        if self.pos_kind == "file_rank":
            return tokens + self.file_emb(self.file_idx) + self.rank_emb(self.rank_idx)
        return tokens


# {
#   "責務": {"HybridPV": "局所 CNN と 81 升 Attention を融合し、方策と WDL 価値を出す。mode で CNN のみ・Attention のみに切り替える"},
#   "フィールド": {
#     "cnn": "局所 CNN（CNN を使う mode のみ）",
#     "embed": "升ごとの線形埋め込み（attention_only のみ）",
#     "tokenizer": "位置符号",
#     "rel_table": "相対位置バイアス表（pos が relative で Attention を使う mode のみ）。(heads, 17*17)、初期値 0",
#     "rel_index": "升の組ごとの相対位置の表への添字（81, 81）",
#     "global_token": "文脈トークン（context が global_token のときのみ）",
#     "encoder": "Attention のエンコーダ（Attention を使う mode のみ）",
#     "norm": "出力の正規化",
#     "policy": "方策ヘッド（升ごとのトークンから）",
#     "wdl": "WDL ヘッド（勝・分・負の 3 値）"
#   }
# }
class HybridPV(nn.Module):
    # {"責務": {"__init__": "mode に応じて層を作る"}, "処理": ["mode に応じて CNN・埋め込み・エンコーダを作る", "文脈トークンと位置符号を作る", "方策と WDL のヘッドを作る"], "引数": {"spec": "HybridSpec"}, "戻り値": []}
    def __init__(self, spec: HybridSpec) -> None:
        super().__init__()
        c, h, w = spec.in_shape
        self.in_shape = spec.in_shape
        self.mode = spec.mode
        self.fusion = spec.fusion
        self.cnn = LocalBoardCNN(c, spec) if spec.mode in ("hybrid", "cnn_only") else None
        self.embed = nn.Linear(c, spec.dim) if spec.mode == "attention_only" else None
        self.tokenizer = BoardTokenizer(spec.dim, spec.pos)
        # cnn_only には文脈トークンを入れない（Attention で結ばれないため）
        use_global = spec.context == "global_token" and spec.mode != "cnn_only"
        self.global_token = nn.Parameter(torch.zeros(1, 1, spec.dim)) if use_global else None
        has_attn = spec.mode != "cnn_only" and spec.attn_layers > 0
        if has_attn:
            layer = nn.TransformerEncoderLayer(
                spec.dim, spec.heads, 4 * spec.dim, dropout=0.0, activation="gelu", batch_first=True, norm_first=True
            )
            self.encoder = nn.TransformerEncoder(layer, spec.attn_layers, enable_nested_tensor=False)
        else:
            self.encoder = None
        # 相対位置バイアスは Attention の注意に足す（初期値 0 なので最初は位置符号なしと同じ）
        self.rel_table = None
        if spec.pos == "relative" and has_attn:
            self.rel_table = nn.Parameter(torch.zeros(spec.heads, RELATIVE_SPAN * RELATIVE_SPAN))
            self.register_buffer("rel_index", _relative_index())
        self.norm = nn.LayerNorm(spec.dim)
        self.policy = nn.Sequential(nn.Linear(spec.dim, 4), nn.Flatten(), nn.Linear(4 * h * w, spec.policy_dim))
        self.wdl = nn.Sequential(nn.Linear(spec.dim, 64), nn.ReLU(), nn.Linear(64, 3))

    # {"責務": {"forward_tokens": "升ごとの出力トークンを返す（局所と全体の到達範囲の検査に使う）"}, "処理": ["盤面を CNN または升埋め込みでトークンにする", "位置符号と文脈トークンを足す", "エンコーダと融合を通して正規化する"], "引数": {"x": "(N, C*9*9)"}, "戻り値": {"tokens": "(N, 81 または 82, dim)。文脈トークンがあれば先頭"}}
    def forward_tokens(self, x: Any) -> Any:
        n = x.shape[0]
        c, h, w = self.in_shape
        planes = x.reshape(n, c, h, w)
        if self.cnn is not None:
            tokens = self.cnn(planes).flatten(2).transpose(1, 2)
        else:
            tokens = self.embed(planes.reshape(n, c, h * w).transpose(1, 2))
        tokens = self.tokenizer(tokens)
        if self.global_token is not None:
            tokens = torch.cat([self.global_token.expand(n, -1, -1), tokens], dim=1)
        if self.encoder is None:
            z = tokens
        elif self.rel_table is not None:
            z = self.encoder(tokens, mask=self._attention_bias(n))
        else:
            z = self.encoder(tokens)
        if self.fusion == "residual" and self.encoder is not None:
            z = z + tokens
        return self.norm(z)

    # {
    #   "責務": {"_attention_bias": "相対位置バイアスを注意のマスクの形にする（全層で共有する）"},
    #   "処理": ["升の組の相対位置で表を引き、(heads, 81, 81) にする", "文脈トークンがあれば先頭の行と列に 0 を足す", "バッチごとに並べて (N*heads, L, L) にする"],
    #   "引数": {"n": "バッチの大きさ"},
    #   "戻り値": {"bias": "(N*heads, L, L)。L は 81 または 82（文脈トークンあり）。MultiheadAttention の attn_mask の形"}
    # }
    def _attention_bias(self, n: int) -> Any:
        bias = self.rel_table[:, self.rel_index]
        if self.global_token is not None:
            bias = F.pad(bias, (1, 0, 1, 0))
        heads, length = bias.shape[0], bias.shape[1]
        return bias.unsqueeze(0).expand(n, -1, -1, -1).reshape(n * heads, length, length)

    # {"責務": {"forward_heads": "トークンから方策ロジットと WDL のロジットを出す"}, "処理": ["文脈トークンを除いた升で方策を作る", "文脈トークンか升の平均で WDL を作る"], "引数": {"z": "(N, 81 または 82, dim)"}, "戻り値": {"logits": "(N, policy_dim)", "wdl_logits": "(N, 3)。0 が勝・1 が分・2 が負"}}
    def forward_heads(self, z: Any) -> Tuple[Any, Any]:
        offset = 1 if self.global_token is not None else 0
        squares = z[:, offset:]
        pooled = z[:, 0] if offset else squares.mean(dim=1)
        return self.policy(squares), self.wdl(pooled)

    # {"責務": {"forward_wdl": "方策ロジットと WDL のロジットを返す"}, "処理": ["トークンを作る", "ヘッドを通す"], "引数": {"x": "(N, C*9*9)"}, "戻り値": {"logits": "(N, policy_dim)", "wdl_logits": "(N, 3)"}}
    def forward_wdl(self, x: Any) -> Tuple[Any, Any]:
        return self.forward_heads(self.forward_tokens(x))

    # {"責務": {"forward": "方策ロジットと価値を返す（learning_core の共通契約）"}, "処理": ["forward_wdl で WDL のロジットを得る", "勝率から敗率を引いて価値とする"], "引数": {"x": "(N, C*9*9)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)。-1 から 1 の範囲"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        logits, wdl_logits = self.forward_wdl(x)
        probs = torch.softmax(wdl_logits, dim=1)
        return logits, probs[:, 0] - probs[:, 2]


# {
#   "責務": {"_relative_index": "81 升の組ごとに相対位置バイアス表への添字を作る"},
#   "処理": ["升の筋と段の差に 8 を足して 0 から 16 の範囲にする", "筋の差と段の差を 17 進数の一つの添字にまとめる"],
#   "引数": {},
#   "戻り値": {"index": "(81, 81) の整数テンソル。0 から 288 の範囲"}
# }
def _relative_index() -> Any:
    coords = _square_coordinates()
    diff = coords[:, None, :] - coords[None, :, :] + (BOARD_SIDE - 1)
    return diff[..., 0] * RELATIVE_SPAN + diff[..., 1]


# {
#   "責務": {"build_hybrid": "HybridSpec から融合モデルを作る"},
#   "処理": ["HybridPV を作る"],
#   "引数": {"spec": "HybridSpec"},
#   "戻り値": {"model": "HybridPV。forward(x) は (logits, value)"},
#   "エラー": {"ValueError": "HybridSpec の検査に失敗した場合（HybridSpec 側で送出）"}
# }
def build_hybrid(spec: HybridSpec) -> HybridPV:
    return HybridPV(spec)


# {
#   "責務": {"benchmark_latency": "推論の平均遅延をバッチ大きさごとに測る（batch1 と batched の比較に使う。GTX1080 の実測は実機で別途行う）"},
#   "処理": ["評価モードにして入力を作る", "各バッチ大きさで 1 回暖機し、repeats 回の平均時間をミリ秒にする", "cuda のときは計測の前後で同期する"],
#   "引数": {
#     "model": "HybridPV。in_shape を持つこと",
#     "batch_sizes": "測るバッチ大きさの列（例 1, 8, 32）",
#     "repeats": "計測の繰り返し数。呼び出し側が指定する（実測の根拠がないため既定値は置かない）",
#     "device": "cpu または cuda"
#   },
#   "戻り値": {"latency_ms": "バッチ大きさをキーにした平均遅延（ミリ秒）"},
#   "エラー": {"ValueError": "repeats が 1 未満、またはバッチ大きさが 1 未満の場合"},
#   "補足": ["速度の数値は実行環境に依存する。この関数は計測の仕組みだけを持ち、性能の判定はしない"]
# }
def benchmark_latency(model: HybridPV, batch_sizes: Sequence[int], repeats: int, device: str = "cpu") -> Dict[int, float]:
    if repeats < 1:
        raise ValueError(f"repeats は 1 以上である必要があります: {repeats}")
    if any(int(b) < 1 for b in batch_sizes):
        raise ValueError(f"バッチ大きさは 1 以上である必要があります: {list(batch_sizes)}")
    model = model.to(device).eval()
    c, h, w = model.in_shape
    latency_ms: Dict[int, float] = {}
    with torch.inference_mode():
        for batch in batch_sizes:
            x = torch.randn(int(batch), c * h * w, device=device)
            # 初回は初期化の時間が混ざるため、計測の前に 1 回だけ流す
            model(x)
            _synchronize(device)
            start = time.perf_counter()
            for _ in range(repeats):
                model(x)
            _synchronize(device)
            latency_ms[int(batch)] = (time.perf_counter() - start) / repeats * 1000.0
    return latency_ms


# {
#   "責務": {"_synchronize": "GPU の計算の完了を待つ（計測の前後で使う）"},
#   "処理": ["device が cuda で始まるときだけ同期する"],
#   "引数": {"device": "cpu または cuda"},
#   "戻り値": {}
# }
def _synchronize(device: str) -> None:
    if str(device).startswith("cuda"):
        torch.cuda.synchronize()


# {
#   "責務": {"count_parameters": "学習可能な重みの総数を数える（同 parameter 比較の確認に使う）"},
#   "処理": ["requires_grad のパラメータの要素数を合計する"],
#   "引数": {"model": "nn.Module"},
#   "戻り値": {"count": "重みの総数"}
# }
def count_parameters(model: nn.Module) -> int:
    return sum(p.numel() for p in model.parameters() if p.requires_grad)


# {
#   "責務": {"hybrid_gain": "融合モデルの強さの利得を求める（HybridGain = Rating(Hybrid) - max(Rating(CNNOnly), Rating(AttentionOnly))）"},
#   "処理": ["CNN のみと Attention のみの高い方の Rating を求める", "融合の Rating からその値を引く"],
#   "引数": {"rating_hybrid": "融合モデルの Rating", "rating_cnn_only": "CNN のみの Rating", "rating_attention_only": "Attention のみの Rating"},
#   "戻り値": {"gain": "HybridGain（正なら融合が両者を上回る）"},
#   "補足": ["Rating の算出は #397-#401 の共有評価に依存するため、この関数は値を受け取るだけ"]
# }
def hybrid_gain(rating_hybrid: float, rating_cnn_only: float, rating_attention_only: float) -> float:
    return float(rating_hybrid) - max(float(rating_cnn_only), float(rating_attention_only))


# {
#   "責務": {"is_hybrid_success": "HybridGain が成功条件（正）を満たすかを判定する"},
#   "処理": ["gain が 0 より大きいかを返す"],
#   "引数": {"gain": "hybrid_gain の戻り値"},
#   "戻り値": {"success": "gain > 0 なら True"}
# }
def is_hybrid_success(gain: float) -> bool:
    return float(gain) > 0.0


# {
#   "責務": {"_square_coordinates": "81 升の筋と段の座標を作る（診断の距離計算用）"},
#   "処理": ["升番号 0 から 80 の筋（0 から 8）と段（0 から 8）を作る"],
#   "引数": {},
#   "戻り値": {"file_rank": "(81, 2) の整数テンソル。列 0 が筋、列 1 が段"}
# }
def _square_coordinates() -> Any:
    index = torch.arange(BOARD_SIDE * BOARD_SIDE)
    return torch.stack([index % BOARD_SIDE, index // BOARD_SIDE], dim=1)


# {
#   "責務": {"attention_entropy": "各問い合わせ升の注意分布のエントロピーを求める（診断用。説明とは断定しない）"},
#   "処理": ["各行の確率に対して -Σ p log p を求める", "値が 0 の要素は寄与 0 とする"],
#   "引数": {"weights": "(N, 81, 81) の注意重み。各行の和が 1"},
#   "戻り値": {"entropy": "(N, 81)。単位は nat"},
#   "エラー": {"ValueError": "末尾の形が (81, 81) でない場合"}
# }
def attention_entropy(weights: Any) -> Any:
    if tuple(weights.shape[-2:]) != (BOARD_SIDE * BOARD_SIDE, BOARD_SIDE * BOARD_SIDE):
        raise ValueError(f"注意重みの末尾は (81, 81) である必要があります: {tuple(weights.shape)}")
    # 1e-30 は log の数値下限（p が 0 のときも有限に保つ）。0 の要素は p * log p が 0 になる
    return -(weights * torch.log(weights.clamp_min(1e-30))).sum(dim=-1)


# {
#   "責務": {"average_attention_distance": "各問い合わせ升が注意を向ける升までの平均距離を求める（診断用）"},
#   "処理": ["升間のチェビシェフ距離（筋と段の差の大きい方）の表を作る", "注意重みで距離を重み付き平均する"],
#   "引数": {"weights": "(N, 81, 81) の注意重み。各行の和が 1"},
#   "戻り値": {"distance": "(N, 81)。単位は升"},
#   "エラー": {"ValueError": "末尾の形が (81, 81) でない場合"},
#   "補足": ["距離の定義（チェビシェフ）は初期値。Issue #402 の診断で見直す"]
# }
def average_attention_distance(weights: Any) -> Any:
    if tuple(weights.shape[-2:]) != (BOARD_SIDE * BOARD_SIDE, BOARD_SIDE * BOARD_SIDE):
        raise ValueError(f"注意重みの末尾は (81, 81) である必要があります: {tuple(weights.shape)}")
    coords = _square_coordinates().to(weights.dtype)
    diff = (coords[:, None, :] - coords[None, :, :]).abs()
    chebyshev = diff.max(dim=-1).values
    return (weights * chebyshev).sum(dim=-1)


# {
#   "責務": {"head_diversity": "ヘッド間の注意分布の違いを求める（診断用。ヘッドが同じことをしていないかを見る）"},
#   "処理": ["ヘッドの組ごとに、問い合わせ升の注意分布の全変動距離（0.5 Σ |p - q|）を求める", "升の平均と、ヘッドの組の平均を取る", "ヘッドが 1 つだけなら 0 とする"],
#   "引数": {"weights": "(N, H, 81, 81) の注意重み。最後の次元の和が 1"},
#   "戻り値": {"diversity": "(N,)。0 から 1 の範囲。0 は全ヘッドが同じ注意、1 は全組が互いに素"},
#   "エラー": {"ValueError": "次元が 4 でない、または末尾の形が (81, 81) でない場合"},
#   "補足": ["ヘッド数 H の組合せは H(H-1)/2 個。H が大きいと計算量が増えるため、長い学習の診断では N を絞る"]
# }
def head_diversity(weights: Any) -> Any:
    if weights.dim() != 4 or tuple(weights.shape[-2:]) != (BOARD_SIDE * BOARD_SIDE, BOARD_SIDE * BOARD_SIDE):
        raise ValueError(f"注意重みは (N, H, 81, 81) である必要があります: {tuple(weights.shape)}")
    heads = weights.shape[1]
    if heads < 2:
        return weights.new_zeros(weights.shape[0])
    total = weights.new_zeros(weights.shape[0])
    pairs = 0
    # ヘッドの組ごとに、升の平均の全変動距離を足す（組の数で割って平均する）
    for i in range(heads):
        for j in range(i + 1, heads):
            total = total + 0.5 * (weights[:, i] - weights[:, j]).abs().sum(dim=-1).mean(dim=-1)
            pairs += 1
    return total / pairs
