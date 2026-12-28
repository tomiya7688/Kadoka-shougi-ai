"""方策・価値モデル（PyTorch）。盤面を (C, H, W) の面として受け取り、方策ロジットと価値を返す。

種類: resnet（畳み込み残差網）、transformer（マスごとのトークン）、residual_mlp（平坦な残差 MLP）、ghostnet（Board-GhostNet、Issue #401）。
NNUE 系は疎な特徴の入力が要るため、この版では未実装（Issue #428）。
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Tuple

import torch
from torch import nn

from .ghostnet import BoardGhostNet, GhostNetConfig

KINDS = ("resnet", "transformer", "residual_mlp", "ghostnet")


# {
#   "責務": {"ModelSpec": "モデルの種類と大きさを表す"},
#   "フィールド": {
#     "kind": "resnet / transformer / residual_mlp / ghostnet",
#     "in_shape": "入力の面 (C, H, W)。入力行は C*H*W 個の平坦な値",
#     "policy_dim": "方策の出力次元",
#     "width": "チャンネル数・埋め込み幅",
#     "depth": "残差ブロック数・Transformer 層数",
#     "heads": "Transformer の注意ヘッド数"
#   },
#   "補足": ["width・depth・heads の既定値は初期値で、実データでの調整は Issue #428 で行う"]
# }
@dataclass(frozen=True)
class ModelSpec:
    kind: str
    in_shape: Tuple[int, int, int]
    policy_dim: int
    width: int = 64  # 初期値、Issue #428
    depth: int = 4  # 初期値、Issue #428
    heads: int = 4  # 初期値、Issue #428

    # {
    #   "責務": {"to_dict": "JSON 用の辞書にする"},
    #   "処理": ["asdict で辞書化し in_shape をリストにする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_dict(self) -> dict:
        d = asdict(self)
        d["in_shape"] = list(self.in_shape)
        return d


# {
#   "責務": {"_ResBlock": "畳み込み 2 層の残差ブロック"},
#   "フィールド": {"body": "Conv-BN-ReLU-Conv-BN"}
# }
class _ResBlock(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["畳み込みと正規化を並べる"], "引数": {"width": "チャンネル数"}, "戻り値": []}
    def __init__(self, width: int) -> None:
        super().__init__()
        self.body = nn.Sequential(
            nn.Conv2d(width, width, 3, padding=1, bias=False),
            nn.BatchNorm2d(width),
            nn.ReLU(),
            nn.Conv2d(width, width, 3, padding=1, bias=False),
            nn.BatchNorm2d(width),
        )

    # {"責務": {"forward": "入力に残差を足して ReLU を通す"}, "処理": ["body を通す", "足して ReLU"], "引数": {"x": "(N, W, H, W)"}, "戻り値": {"y": "同じ形"}}
    def forward(self, x: Any) -> Any:
        return torch.relu(x + self.body(x))


# {
#   "責務": {"ResNetPV": "畳み込み残差網。方策ヘッドと価値ヘッドを持つ"},
#   "フィールド": {"stem": "入力の畳み込み", "blocks": "残差ブロック列", "policy": "方策ヘッド", "value": "価値ヘッド"}
# }
class ResNetPV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["stem・ブロック・2 つのヘッドを作る"], "引数": {"spec": "ModelSpec"}, "戻り値": []}
    def __init__(self, spec: ModelSpec) -> None:
        super().__init__()
        c, h, w = spec.in_shape
        self.in_shape = spec.in_shape
        self.stem = nn.Sequential(nn.Conv2d(c, spec.width, 3, padding=1, bias=False), nn.BatchNorm2d(spec.width), nn.ReLU())
        self.blocks = nn.Sequential(*[_ResBlock(spec.width) for _ in range(spec.depth)])
        self.policy = nn.Sequential(
            nn.Conv2d(spec.width, 8, 1), nn.ReLU(), nn.Flatten(), nn.Linear(8 * h * w, spec.policy_dim)
        )
        self.value = nn.Sequential(
            nn.Conv2d(spec.width, 4, 1), nn.ReLU(), nn.Flatten(), nn.Linear(4 * h * w, 64), nn.ReLU(), nn.Linear(64, 1), nn.Tanh()
        )

    # {"責務": {"forward": "方策ロジットと価値を返す"}, "処理": ["平坦な入力を面へ戻す", "胴体とヘッドを通す"], "引数": {"x": "(N, C*H*W)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        h = self.blocks(self.stem(x.reshape(x.shape[0], *self.in_shape)))
        return self.policy(h), self.value(h)[:, 0]


# {
#   "責務": {"TransformerPV": "マスをトークンとする Transformer エンコーダ。位置埋め込みを学習する"},
#   "フィールド": {"embed": "マスの特徴の埋め込み", "pos": "位置埋め込み", "encoder": "エンコーダ", "policy": "方策ヘッド", "value": "価値ヘッド"}
# }
class TransformerPV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["埋め込み・エンコーダ・ヘッドを作る"], "引数": {"spec": "ModelSpec"}, "戻り値": [], "エラー": {"ValueError": "width が heads で割り切れない"}}
    def __init__(self, spec: ModelSpec) -> None:
        super().__init__()
        if spec.width % spec.heads != 0:
            raise ValueError("width は heads で割り切れる必要があります")
        c, h, w = spec.in_shape
        self.in_shape = spec.in_shape
        self.embed = nn.Linear(c, spec.width)
        self.pos = nn.Parameter(torch.zeros(1, h * w, spec.width))
        nn.init.normal_(self.pos, std=0.02)
        layer = nn.TransformerEncoderLayer(
            spec.width, spec.heads, 4 * spec.width, dropout=0.0, activation="gelu", batch_first=True, norm_first=True
        )
        self.encoder = nn.TransformerEncoder(layer, spec.depth, enable_nested_tensor=False)
        self.norm = nn.LayerNorm(spec.width)
        self.policy = nn.Sequential(nn.Linear(spec.width, 4), nn.Flatten(), nn.Linear(4 * h * w, spec.policy_dim))
        self.value = nn.Sequential(nn.Linear(spec.width, 64), nn.ReLU(), nn.Linear(64, 1), nn.Tanh())

    # {"責務": {"forward": "方策ロジットと価値を返す"}, "処理": ["(N, C, H*W) をトークン列にする", "埋め込みと位置を足してエンコードする", "方策はトークンごと、価値は平均で出す"], "引数": {"x": "(N, C*H*W)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        c, h, w = self.in_shape
        tokens = x.reshape(x.shape[0], c, h * w).transpose(1, 2)
        z = self.norm(self.encoder(self.embed(tokens) + self.pos))
        return self.policy(z), self.value(z.mean(dim=1))[:, 0]


# {
#   "責務": {"ResidualMLPPV": "平坦な入力を LayerNorm 付きの残差ブロックで処理する MLP"},
#   "フィールド": {"inp": "入力の線形層", "blocks": "残差ブロック列", "policy": "方策ヘッド", "value": "価値ヘッド"}
# }
class ResidualMLPPV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["入力層・残差ブロック・ヘッドを作る"], "引数": {"spec": "ModelSpec"}, "戻り値": []}
    def __init__(self, spec: ModelSpec) -> None:
        super().__init__()
        c, h, w = spec.in_shape
        width = spec.width * 4
        self.inp = nn.Linear(c * h * w, width)
        self.blocks = nn.ModuleList(
            [nn.Sequential(nn.LayerNorm(width), nn.Linear(width, width), nn.GELU(), nn.Linear(width, width)) for _ in range(spec.depth)]
        )
        self.policy = nn.Linear(width, spec.policy_dim)
        self.value = nn.Sequential(nn.Linear(width, 1), nn.Tanh())

    # {"責務": {"forward": "方策ロジットと価値を返す"}, "処理": ["入力層を通す", "残差ブロックを順に足す", "ヘッドを通す"], "引数": {"x": "(N, C*H*W)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        h = self.inp(x)
        for block in self.blocks:
            h = h + block(h)
        return self.policy(h), self.value(h)[:, 0]


# {
#   "責務": {"build_model": "ModelSpec からモデルを作る"},
#   "処理": ["種類を検査する", "対応するクラスを作る", "ghostnet は width を段の幅、depth を段数にし、expand を 2 倍にする"],
#   "引数": {"spec": "ModelSpec"},
#   "戻り値": {"model": "nn.Module。forward(x) は (logits, value)"},
#   "エラー": {"ValueError": "未知の種類、または ghostnet の盤面が 9x9 でない"}
# }
def build_model(spec: ModelSpec) -> nn.Module:
    if spec.kind == "resnet":
        return ResNetPV(spec)
    if spec.kind == "transformer":
        return TransformerPV(spec)
    if spec.kind == "residual_mlp":
        return ResidualMLPPV(spec)
    if spec.kind == "ghostnet":
        c, h, w = spec.in_shape
        if (h, w) != (9, 9) or spec.policy_dim % 81 != 0:
            raise ValueError("ghostnet は 9x9 の入力と 81 の倍数の policy_dim が必要です")
        return BoardGhostNet(GhostNetConfig(
            input_channels=c, width=spec.width, expand_channels=2 * spec.width, blocks=spec.depth,
            policy_channels=spec.policy_dim // 81))
    raise ValueError(f"モデルの種類が未知です: {spec.kind}（{KINDS}）")
