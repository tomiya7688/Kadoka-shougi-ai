"""方策・価値モデル（PyTorch）。盤面を (C, H, W) の面として受け取り、方策ロジットと価値を返す。

種類: resnet（畳み込み残差網）、transformer（マスごとのトークン）、residual_mlp（平坦な残差 MLP）、gnn（マスを節点とするグラフの メッセージ伝播。Issue #266）。
gnn の辺は盤面の隣接（8 近傍）だけです。駒の利き（attack/control）の辺は未実装（依存: 将棋・チェスの入力面の規約）。
NNUE 系は疎な特徴の入力が要るため、この版では未実装（Issue #428）。
"""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Tuple

import torch
from torch import nn

KINDS = ("resnet", "transformer", "residual_mlp", "gnn")


# {
#   "責務": {"ModelSpec": "モデルの種類と大きさを表す"},
#   "フィールド": {
#     "kind": "resnet / transformer / residual_mlp / gnn",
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
#   "責務": {"grid_adjacency": "H×W の盤の 8 近傍隣接を、自己ループ付きで正規化した行列にする"},
#   "処理": ["マスの番号を求める", "8 近傍と自分自身に 1 を置く", "行ごとの和で割る（D^-1 (A + I)）"],
#   "引数": {"h": "盤の行数", "w": "盤の列数"},
#   "戻り値": {"adj": "(H*W, H*W) の float テンソル。行の和は 1"},
#   "エラー": {"ValueError": "h または w が 1 未満"},
#   "補足": ["辺は盤面の隣接だけ。駒の利きの辺は未実装（依存: 将棋・チェスの入力面の規約）"]
# }
def grid_adjacency(h: int, w: int) -> torch.Tensor:
    if h < 1 or w < 1:
        raise ValueError("盤の大きさは 1 以上が必要です")
    n = h * w
    adj = torch.eye(n)
    for r in range(h):
        for c in range(w):
            for dr in (-1, 0, 1):
                for dc in (-1, 0, 1):
                    rr, cc = r + dr, c + dc
                    if 0 <= rr < h and 0 <= cc < w:
                        adj[r * w + c, rr * w + cc] = 1.0
    return adj / adj.sum(dim=1, keepdim=True)


# {
#   "責務": {"edge_adjacency": "任意の節点数と無向の辺の一覧から、自己ループ付きで正規化した隣接行列を作る（駒の利きなど関係グラフの共通の入口）"},
#   "処理": ["節点の数を検査する", "各辺の両端が範囲内かを検査する", "対称に 1 を置き、自分自身にも 1 を置く", "行ごとの和で割る（D^-1 (A + I)）"],
#   "引数": {"num_nodes": "節点の数（1 以上）", "edges": "(節点 a, 節点 b) の並び。無向として扱う"},
#   "戻り値": {"adj": "(num_nodes, num_nodes) の float テンソル。行の和は 1"},
#   "エラー": {"ValueError": "num_nodes が 1 未満、または辺の端が 0 から num_nodes-1 の外"},
#   "補足": ["辺の作り方（将棋・チェスの利き、麻雀・テトリスの関係）は、各ゲームの入力面の規約が決まるまで呼び出し側が決める（仕様不足 #266）"]
# }
def edge_adjacency(num_nodes: int, edges: Any) -> torch.Tensor:
    if num_nodes < 1:
        raise ValueError("節点の数は 1 以上が必要です")
    adj = torch.eye(num_nodes)
    for a, b in edges:
        if not (0 <= a < num_nodes and 0 <= b < num_nodes):
            raise ValueError(f"辺の端が範囲外です: ({a}, {b})（節点数 {num_nodes}）")
        adj[a, b] = 1.0
        adj[b, a] = 1.0
    return adj / adj.sum(dim=1, keepdim=True)


# {
#   "責務": {"GNNPV":"マスを節点とするグラフ上でメッセージ伝播し、方策ヘッドと価値ヘッドを持つ"},
#   "フィールド": {"adj": "正規化した隣接行列（固定の buffer）", "embed": "節点の特徴の埋め込み", "messages": "伝播の線形層列", "updates": "更新の層列", "ffns": "節点ごとの 4 倍幅の全結合（Transformer の FFN に対応）", "norms": "層正規化", "policy": "方策ヘッド", "value": "価値ヘッド"},
#   "補足": ["Transformer と同じ入出力。層の重み数は Transformer の 1 層と同程度になるよう FFN を持つ"]
# }
class GNNPV(nn.Module):
    # {"責務": {"__init__": "隣接行列と層を作る"}, "処理": ["盤の隣接を buffer に置く", "埋め込み・伝播・更新・ヘッドを作る"], "引数": {"spec": "ModelSpec"}, "戻り値": [], "エラー": {"ValueError": "盤の大きさが 1 未満"}}
    def __init__(self, spec: ModelSpec) -> None:
        super().__init__()
        c, h, w = spec.in_shape
        self.in_shape = spec.in_shape
        self.register_buffer("adj", grid_adjacency(h, w))
        self.embed = nn.Linear(c, spec.width)
        self.messages = nn.ModuleList([nn.Linear(spec.width, spec.width) for _ in range(spec.depth)])
        self.updates = nn.ModuleList([nn.Linear(2 * spec.width, spec.width) for _ in range(spec.depth)])
        self.ffns = nn.ModuleList(
            [nn.Sequential(nn.Linear(spec.width, 4 * spec.width), nn.GELU(), nn.Linear(4 * spec.width, spec.width)) for _ in range(spec.depth)]
        )
        self.norms = nn.ModuleList([nn.LayerNorm(spec.width) for _ in range(spec.depth)])
        self.policy = nn.Sequential(nn.Linear(spec.width, 4), nn.Flatten(), nn.Linear(4 * h * w, spec.policy_dim))
        self.value = nn.Sequential(nn.Linear(spec.width, 64), nn.ReLU(), nn.Linear(64, 1), nn.Tanh())

    # {"責務": {"forward": "方策ロジットと価値を返す"}, "処理": ["(N, C, H*W) を節点の特徴にする", "隣接で平均したメッセージを作る", "メッセージと自分を合わせて更新し、残差で足す", "FFN を残差で足して正規化する", "方策は節点ごと、価値は平均で出す"], "引数": {"x": "(N, C*H*W)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        c, h, w = self.in_shape
        z = self.embed(x.reshape(x.shape[0], c, h * w).transpose(1, 2))
        for msg, upd, ffn, norm in zip(self.messages, self.updates, self.ffns, self.norms):
            m = torch.matmul(self.adj, torch.relu(msg(z)))
            z = z + torch.relu(upd(torch.cat([z, m], dim=-1)))
            z = norm(z + ffn(z))
        return self.policy(z), self.value(z.mean(dim=1))[:, 0]


# {
#   "責務": {"build_model": "ModelSpec からモデルを作る"},
#   "処理": ["種類を検査する", "対応するクラスを作る"],
#   "引数": {"spec": "ModelSpec"},
#   "戻り値": {"model": "nn.Module。forward(x) は (logits, value)"},
#   "エラー": {"ValueError": "未知の種類"}
# }
def build_model(spec: ModelSpec) -> nn.Module:
    if spec.kind == "resnet":
        return ResNetPV(spec)
    if spec.kind == "transformer":
        return TransformerPV(spec)
    if spec.kind == "residual_mlp":
        return ResidualMLPPV(spec)
    if spec.kind == "gnn":
        return GNNPV(spec)
    raise ValueError(f"モデルの種類が未知です: {spec.kind}（{KINDS}）")


# {
#   "責務": {"count_parameters": "モデルの学習する重みの総数を数える（比較の parameter 帯に使う）"},
#   "処理": ["requires_grad の付いた要素数を足す"],
#   "引数": {"model": "nn.Module"},
#   "戻り値": {"count": "学習する重みの総数（int）"}
# }
def count_parameters(model: nn.Module) -> int:
    return sum(p.numel() for p in model.parameters() if p.requires_grad)
