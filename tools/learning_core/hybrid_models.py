"""魔女ヒヒル（Issue #402）: 局所 CNN と 81 升 Global Attention の融合モデル（PyTorch）。

盤面 (C, 9, 9) を局所 CNN で特徴にし、81 升のトークンへ変換して全升 self-attention で統合する。
比較用に CNN のみ（cnn_only）と Attention のみ（attention_only）を同じ入出力で作れる。
方策は升ごとのトークンから、価値は WDL（勝・分・負）の期待値（勝率 - 敗率）から出す。
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Tuple

import torch
from torch import nn

from .models import _ResBlock

MODES = ("hybrid", "cnn_only", "attention_only")
FUSIONS = ("sequential", "residual")
CONTEXTS = ("none", "broadcast", "global_token")
POSITIONS = ("learned", "file_rank", "relative", "none")
BOARD_SIDE = 9


# {
#   "責務": {"HybridSpec": "ヒヒルの比較条件（局所の深さ・トークン幅・融合・文脈・位置符号）を表す"},
#   "フィールド": {
#     "in_shape": "入力の面 (C, 9, 9)。入力行は C*9*9 個の平坦な値",
#     "policy_dim": "方策の出力次元",
#     "mode": "hybrid（CNN と Attention）/ cnn_only（Attention を使わない）/ attention_only（CNN を使わない）",
#     "cnn_blocks": "Attention の前に置く残差ブロック数（局所の成熟度の sweep 軸）。attention_only では使わない",
#     "cnn_channels": "局所 CNN のチャンネル数（Issue #402 の Hihiru-M 候補は 128）。attention_only では使わない",
#     "dim": "トークン幅 D。CNN の出力は 1x1 畳み込みで D に合わせる（cnn_channels と D は別の値にできる）",
#     "attn_layers": "Attention 層数。cnn_only では使わない",
#     "heads": "Attention のヘッド数。dim の約数",
#     "fusion": "sequential（CNN → Attention → ヘッド）/ residual（エンコーダ出力に CNN トークンを足してからヘッド）",
#     "context": "none（文脈値を使わない対照）/ broadcast（文脈値を全升の面に複製する）/ global_token（学習する文脈トークンを先頭に置き、context_dim が正なら文脈値の射影を足す。cnn_only では文脈値と併用できない）",
#     "pos": "learned（81 升の学習埋め込み）/ file_rank（筋と段の埋め込みの和）/ relative（Attention のスコアに足す相対位置バイアス）/ none（対照）",
#     "context_dim": "盤外の文脈値（持駒・手番など）の個数。入力行は C*81 個の面の後ろに context_dim 個を並べる"
#   },
#   "補足": [
#     "既定値は Issue #402 の Hihiru-M 初期候補（CNN 128ch・6 ブロック、D=192、Attention 2 層、6 ヘッド）に合わせた初期値で、実測に基づく調整は Issue #402 で行う",
#     "持駒の値の並びは共有 feature schema（#397-#401）が未確定のため、このモデルは個数 context_dim だけを受け取る（暫定の符号化は tools/hihiru/features.py、Issue #402）",
#     "C（interleaved）融合は Issue #402 本文で research 扱いのため作らない"
#   ]
# }
@dataclass(frozen=True)
class HybridSpec:
    in_shape: Tuple[int, int, int]
    policy_dim: int
    mode: str = "hybrid"
    cnn_blocks: int = 6  # 初期値、Issue #402（Hihiru-M 候補の残差ブロック 6。Local maturity sweep で 3/6/10 を比較）
    cnn_channels: int = 128  # 初期値、Issue #402（Hihiru-M 候補の CNN チャンネル 128）
    dim: int = 192  # 初期値、Issue #402（Hihiru-M 候補のトークン幅 D=192）
    attn_layers: int = 2  # 初期値、Issue #402（Attention budget の基準、2 層）
    heads: int = 6  # 初期値、Issue #402（Hihiru-M 候補の 6 ヘッド。192 は 6 で割り切れる）
    fusion: str = "sequential"
    context: str = "none"
    pos: str = "learned"
    context_dim: int = 0

    # {
    #   "責務": {"__post_init__": "設定値の組み合わせを検査する"},
    #   "処理": ["盤が 9x9 か確かめる", "列挙値と数値の範囲を確かめる", "cnn_channels・dim が正か確かめる", "文脈の指定と context_dim の組を確かめる", "dim が heads で割り切れるか確かめる"],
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
        if self.cnn_blocks < 0 or self.attn_layers < 0 or self.dim <= 0 or self.heads <= 0 or self.cnn_channels <= 0:
            raise ValueError("cnn_blocks・attn_layers は 0 以上、dim・heads・cnn_channels は正の数である必要があります")
        if self.mode != "cnn_only" and self.dim % self.heads != 0:
            raise ValueError("dim は heads で割り切れる必要があります")
        if self.context_dim < 0 or (self.context == "broadcast" and self.context_dim == 0):
            raise ValueError("context_dim は 0 以上で、broadcast では正の数である必要があります")
        if self.mode == "cnn_only" and self.context == "global_token" and self.context_dim > 0:
            raise ValueError("cnn_only は文脈トークンを使えないため、文脈値は broadcast で与えてください")

    # {"責務": {"to_dict": "JSON 用の辞書にする"}, "処理": ["asdict で辞書化し in_shape をリストにする"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> dict:
        d = asdict(self)
        d["in_shape"] = list(self.in_shape)
        return d


# {
#   "責務": {"LocalBoardCNN": "盤面面を残差 CNN で局所特徴にし、トークン幅 D の面へ合わせる。9x9 を保つ"},
#   "フィールド": {"stem": "入力の 3x3 畳み込み（cnn_channels）", "blocks": "残差ブロック列", "proj": "cnn_channels と dim が違うときの 1x1 畳み込み（同じなら恒等）"}
# }
class LocalBoardCNN(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["入力の畳み込みを cnn_channels で作る", "残差ブロックを cnn_blocks 個並べる", "cnn_channels と dim が違えば 1x1 畳み込みで dim に合わせる"], "引数": {"in_channels": "入力の面の数", "spec": "HybridSpec"}, "戻り値": []}
    def __init__(self, in_channels: int, spec: HybridSpec) -> None:
        super().__init__()
        self.stem = nn.Sequential(nn.Conv2d(in_channels, spec.cnn_channels, 3, padding=1, bias=False), nn.BatchNorm2d(spec.cnn_channels), nn.ReLU())
        self.blocks = nn.Sequential(*[_ResBlock(spec.cnn_channels) for _ in range(spec.cnn_blocks)])
        self.proj = nn.Identity() if spec.cnn_channels == spec.dim else nn.Conv2d(spec.cnn_channels, spec.dim, 1)

    # {"責務": {"forward": "盤面面を局所特徴の面にする"}, "処理": ["stem を通す", "残差ブロックを順に通す", "proj で dim のチャンネルに合わせる"], "引数": {"planes": "(N, C, 9, 9)"}, "戻り値": {"feature": "(N, dim, 9, 9)"}}
    def forward(self, planes: Any) -> Any:
        return self.proj(self.blocks(self.stem(planes)))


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
#     "global_token": "文脈トークン（context が global_token のときのみ）",
#     "context_proj": "文脈値を文脈トークンへ足す線形層（context_dim が正のときのみ）",
#     "rel_bias": "相対位置バイアス表 (heads, 17*17)（pos が relative のときのみ）",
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
        self.context = spec.context
        self.context_dim = spec.context_dim
        self.heads = spec.heads
        if spec.context == "broadcast":
            c += spec.context_dim
        self.cnn = LocalBoardCNN(c, spec) if spec.mode in ("hybrid", "cnn_only") else None
        self.embed = nn.Linear(c, spec.dim) if spec.mode == "attention_only" else None
        self.tokenizer = BoardTokenizer(spec.dim, spec.pos)
        # cnn_only には文脈トークンを入れない（Attention で結ばれないため）
        use_global = spec.context == "global_token" and spec.mode != "cnn_only"
        self.global_token = nn.Parameter(torch.zeros(1, 1, spec.dim)) if use_global else None
        self.context_proj = nn.Linear(spec.context_dim, spec.dim) if use_global and spec.context_dim > 0 else None
        has_attn = spec.mode != "cnn_only" and spec.attn_layers > 0
        if has_attn:
            layer = nn.TransformerEncoderLayer(
                spec.dim, spec.heads, 4 * spec.dim, dropout=0.0, activation="gelu", batch_first=True, norm_first=True
            )
            self.encoder = nn.TransformerEncoder(layer, spec.attn_layers, enable_nested_tensor=False)
        else:
            self.encoder = None
        if spec.pos == "relative" and has_attn:
            side = 2 * BOARD_SIDE - 1
            self.rel_bias = nn.Parameter(torch.zeros(spec.heads, side * side))
            coords = _square_coordinates()
            diff = coords[:, None, :] - coords[None, :, :] + BOARD_SIDE - 1
            self.register_buffer("rel_index", diff[..., 0] * side + diff[..., 1])
        else:
            self.rel_bias = None
        self.norm = nn.LayerNorm(spec.dim)
        self.policy = nn.Sequential(nn.Linear(spec.dim, 4), nn.Flatten(), nn.Linear(4 * h * w, spec.policy_dim))
        self.wdl = nn.Sequential(nn.Linear(spec.dim, 64), nn.ReLU(), nn.Linear(64, 3))

    # {"責務": {"_embed_tokens": "入力行をエンコーダ前のトークン列にする"}, "処理": ["盤面の面と文脈値を分ける", "broadcast なら文脈値を全升の面に複製して足す", "CNN または升埋め込みでトークンにして位置符号を足す", "文脈トークンがあれば文脈値の射影を足して先頭に置く"], "引数": {"x": "(N, C*81+context_dim)"}, "戻り値": {"tokens": "(N, 81 または 82, dim)"}, "エラー": {"ValueError": "入力行の長さが合わない場合"}}
    def _embed_tokens(self, x: Any) -> Any:
        n = x.shape[0]
        c, h, w = self.in_shape
        if x.shape[1] != c * h * w + self.context_dim:
            raise ValueError(f"入力行の長さは {c * h * w + self.context_dim} である必要があります: {x.shape[1]}")
        planes = x[:, : c * h * w].reshape(n, c, h, w)
        values = x[:, c * h * w :]
        if self.context == "broadcast":
            planes = torch.cat([planes, values[:, :, None, None].expand(-1, -1, h, w)], dim=1)
        if self.cnn is not None:
            tokens = self.cnn(planes).flatten(2).transpose(1, 2)
        else:
            tokens = self.embed(planes.flatten(2).transpose(1, 2))
        tokens = self.tokenizer(tokens)
        if self.global_token is not None:
            token = self.global_token.expand(n, -1, -1)
            if self.context_proj is not None:
                token = token + self.context_proj(values)[:, None, :]
            tokens = torch.cat([token, tokens], dim=1)
        return tokens

    # {"責務": {"_attention_mask": "相対位置バイアスを Attention のスコアに足す形にする"}, "処理": ["升の組ごとのバイアスを表から引く", "文脈トークンの行と列は 0 にする", "バッチ数だけ複製する"], "引数": {"n": "バッチ数", "length": "トークン数"}, "戻り値": {"mask": "(n*heads, length, length)。相対位置バイアスを使わないときは None"}}
    def _attention_mask(self, n: int, length: int) -> Any:
        if self.rel_bias is None:
            return None
        bias = self.rel_bias[:, self.rel_index]
        offset = length - BOARD_SIDE * BOARD_SIDE
        return nn.functional.pad(bias, (offset, 0, offset, 0)).repeat(n, 1, 1)

    # {"責務": {"forward_tokens": "升ごとの出力トークンを返す（局所と全体の到達範囲の検査に使う）"}, "処理": ["入力行をトークンにする", "エンコーダと融合を通して正規化する"], "引数": {"x": "(N, C*81+context_dim)"}, "戻り値": {"tokens": "(N, 81 または 82, dim)。文脈トークンがあれば先頭"}}
    def forward_tokens(self, x: Any) -> Any:
        tokens = self._embed_tokens(x)
        if self.encoder is None:
            return self.norm(tokens)
        z = self.encoder(tokens, mask=self._attention_mask(tokens.shape[0], tokens.shape[1]))
        if self.fusion == "residual":
            z = z + tokens
        return self.norm(z)

    # {"責務": {"attention_maps": "層ごと・ヘッドごとの升間の注意重みを返す（診断用。説明とは断定しない）"}, "処理": ["各層を手順どおりに適用しながら注意重みを集める", "文脈トークンの行と列を除き、行の和が 1 になるよう割り直す"], "引数": {"x": "(N, C*81+context_dim)"}, "戻り値": {"maps": "層数ぶんの (N, heads, 81, 81) のリスト。Attention が無ければ空"}, "補足": ["dropout は 0 のため forward_tokens と同じ計算になる"]}
    @torch.no_grad()
    def attention_maps(self, x: Any) -> list:
        if self.encoder is None:
            return []
        z = self._embed_tokens(x)
        mask = self._attention_mask(z.shape[0], z.shape[1])
        offset = 1 if self.global_token is not None else 0
        maps = []
        for layer in self.encoder.layers:
            h = layer.norm1(z)
            attended, weights = layer.self_attn(h, h, h, attn_mask=mask, need_weights=True, average_attn_weights=False)
            z = z + attended
            z = z + layer.linear2(layer.activation(layer.linear1(layer.norm2(z))))
            squares = weights[:, :, offset:, offset:]
            maps.append(squares / squares.sum(dim=-1, keepdim=True).clamp_min(1e-30))  # 1e-30 は 0 除算を避ける下限
        return maps

    # {"責務": {"forward_heads": "トークンから方策ロジットと WDL のロジットを出す"}, "処理": ["文脈トークンを除いた升で方策を作る", "文脈トークンか升の平均で WDL を作る"], "引数": {"z": "(N, 81 または 82, dim)"}, "戻り値": {"logits": "(N, policy_dim)", "wdl_logits": "(N, 3)。0 が勝・1 が分・2 が負"}}
    def forward_heads(self, z: Any) -> Tuple[Any, Any]:
        offset = 1 if self.global_token is not None else 0
        squares = z[:, offset:]
        pooled = z[:, 0] if offset else squares.mean(dim=1)
        return self.policy(squares), self.wdl(pooled)

    # {"責務": {"forward_wdl": "方策ロジットと WDL のロジットを返す"}, "処理": ["トークンを作る", "ヘッドを通す"], "引数": {"x": "(N, C*81+context_dim)"}, "戻り値": {"logits": "(N, policy_dim)", "wdl_logits": "(N, 3)"}}
    def forward_wdl(self, x: Any) -> Tuple[Any, Any]:
        return self.forward_heads(self.forward_tokens(x))

    # {"責務": {"forward": "方策ロジットと価値を返す（learning_core の共通契約）"}, "処理": ["forward_wdl で WDL のロジットを得る", "勝率から敗率を引いて価値とする"], "引数": {"x": "(N, C*81+context_dim)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)。-1 から 1 の範囲"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        logits, wdl_logits = self.forward_wdl(x)
        probs = torch.softmax(wdl_logits, dim=1)
        return logits, probs[:, 0] - probs[:, 2]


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
#   "責務": {"head_diversity": "ヘッド間の注意分布の違いを求める（診断用）"},
#   "処理": ["全てのヘッドの組で、問い合わせ升ごとの全変動距離を求める", "組と升とバッチで平均する"],
#   "引数": {"weights": "(N, heads, 81, 81) の注意重み"},
#   "戻り値": {"diversity": "0（全ヘッドが同じ）から 1（重ならない）の数。ヘッドが 1 つなら 0"},
#   "補足": ["全変動距離を使う定義は初期値で、Issue #402 の診断で見直す"]
# }
def head_diversity(weights: Any) -> float:
    heads = weights.shape[1]
    if heads < 2:
        return 0.0
    values = [0.5 * (weights[:, i] - weights[:, j]).abs().sum(dim=-1).mean() for i in range(heads) for j in range(i + 1, heads)]
    return float(torch.stack(values).mean())
