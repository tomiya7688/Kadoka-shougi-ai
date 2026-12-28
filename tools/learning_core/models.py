"""方策・価値モデル（PyTorch）。盤面を (C, H, W) の面として受け取り、方策ロジットと価値を返す。

種類: resnet（畳み込み残差網）、transformer（マスごとのトークン）、residual_mlp（平坦な残差 MLP）、
mbconv（盤面 9x9 を縮小せず保つ MBConv / Fused-MBConv の残差網。Issue #399）。
NNUE 系は疎な特徴の入力が要るため、この版では未実装（Issue #428）。
"""

from __future__ import annotations

import math
from dataclasses import asdict, dataclass, replace
from typing import Any, Tuple

import torch
from torch import nn

KINDS = ("resnet", "transformer", "residual_mlp", "mbconv")

# MBConv 系で選べるブロック種類。mbconv は 1x1 拡張 + depthwise、fused は kxk の通常畳み込み 1 層で拡張する。
MBCONV_BLOCKS = ("mbconv", "fused_mbconv")

# MBConv の拡張率・カーネルの比較対象（Issue #399）。既定値は別に決め、r=6 を自動の既定にしない。
EXPANSION_CONFIGS = (2, 4, 6)
KERNEL_CONFIGS = (3, 5, 7)

# 山の上のプロペラスライムの大きさ別の初期構成（Issue #399）。幅と深さは microbenchmark と parameter matching 後に固定する。
PROPELLER_PRESETS = {
    "S": {"width": 96, "depth": 4},  # 初期値、Issue #399
    "M": {"width": 128, "depth": 6},  # 初期値、Issue #399
    "L": {"width": 192, "depth": 8},  # 初期値、Issue #399
    "XL": {"width": 256, "depth": 10},  # 初期値、Issue #399
}


# {
#   "責務": {"ModelSpec": "モデルの種類と大きさを表す"},
#   "フィールド": {
#     "kind": "resnet / transformer / residual_mlp / mbconv",
#     "in_shape": "入力の面 (C, H, W)。入力行は C*H*W 個の平坦な値",
#     "policy_dim": "方策の出力次元",
#     "width": "チャンネル数・埋め込み幅",
#     "depth": "残差ブロック数・Transformer 層数",
#     "heads": "Transformer の注意ヘッド数",
#     "expansion": "MBConv の拡張率（1 で拡張なし）。比較は 2 / 4 / 6",
#     "kernel": "MBConv の kxk カーネル（奇数）。比較は 3 / 5 / 7",
#     "se_ratio": "SE の縮小率。0 で SE なし",
#     "block": "mbconv / fused_mbconv"
#   },
#   "補足": ["width・depth・heads・expansion・kernel・se_ratio の既定値は初期値で、実測による調整は Issue #399 で行う"]
# }
@dataclass(frozen=True)
class ModelSpec:
    kind: str
    in_shape: Tuple[int, int, int]
    policy_dim: int
    width: int = 64  # 初期値、Issue #428
    depth: int = 4  # 初期値、Issue #428
    heads: int = 4  # 初期値、Issue #428
    expansion: int = 4  # 初期値、Issue #399
    kernel: int = 3  # 初期値、Issue #399
    se_ratio: float = 0.25  # 初期値、Issue #399
    block: str = "mbconv"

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
        self.stem = nn.Sequential(
            nn.Conv2d(c, spec.width, 3, padding=1, bias=False), nn.BatchNorm2d(spec.width), nn.ReLU()
        )
        self.blocks = nn.Sequential(*[_ResBlock(spec.width) for _ in range(spec.depth)])
        self.policy = nn.Sequential(
            nn.Conv2d(spec.width, 8, 1), nn.ReLU(), nn.Flatten(), nn.Linear(8 * h * w, spec.policy_dim)
        )
        self.value = nn.Sequential(
            nn.Conv2d(spec.width, 4, 1),
            nn.ReLU(),
            nn.Flatten(),
            nn.Linear(4 * h * w, 64),
            nn.ReLU(),
            nn.Linear(64, 1),
            nn.Tanh(),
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
            [
                nn.Sequential(nn.LayerNorm(width), nn.Linear(width, width), nn.GELU(), nn.Linear(width, width))
                for _ in range(spec.depth)
            ]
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
#   "責務": {"_group_norm": "チャンネル数に合う GroupNorm を作る。BatchNorm は自動採用しない（Issue #399）"},
#   "処理": ["チャンネル数と 8 の最大公約数をグループ数にする"],
#   "引数": {"channels": "チャンネル数"},
#   "戻り値": {"norm": "nn.GroupNorm"}
# }
def _group_norm(channels: int) -> nn.GroupNorm:
    return nn.GroupNorm(math.gcd(channels, 8), channels)


# {
#   "責務": {"_MBConvBlock": "拡張・depthwise（または fused の kxk）・任意の SE・射影を持つ、解像度を変えない残差ブロック（Issue #399）"},
#   "フィールド": {"body": "ブロックの層列", "residual": "入出力が同じ形なので常に残差を足す"}
# }
class _MBConvBlock(nn.Module):
    # {
    #   "責務": {"__init__": "ブロックの層を作る"},
    #   "処理": ["拡張率が 1 より大きい時だけ拡張層を作る", "fused は kxk の通常畳み込みで拡張する", "se_ratio が 0 より大きい時だけ SE を作る", "1x1 で射影する"],
    #   "引数": {"width": "入出力のチャンネル数", "expansion": "拡張率", "kernel": "奇数の kxk", "se_ratio": "SE の縮小率。0 で SE なし", "block": "mbconv / fused_mbconv"},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "拡張率が 1 未満、kernel が正の奇数でない、se_ratio が 0 から 1 の外、未知の block"}
    # }
    def __init__(self, width: int, expansion: int, kernel: int, se_ratio: float, block: str) -> None:
        super().__init__()
        if expansion < 1:
            raise ValueError("expansion は 1 以上である必要があります")
        if kernel < 1 or kernel % 2 == 0:
            raise ValueError("kernel は正の奇数である必要があります")
        if not 0.0 <= se_ratio <= 1.0:
            raise ValueError("se_ratio は 0 以上 1 以下である必要があります")
        if block not in MBCONV_BLOCKS:
            raise ValueError(f"ブロックの種類が未知です: {block}（{MBCONV_BLOCKS}）")
        mid = width * expansion
        layers: list[nn.Module] = []
        if block == "fused_mbconv":
            if expansion > 1:
                layers += [nn.Conv2d(width, mid, kernel, padding=kernel // 2, bias=False), _group_norm(mid), nn.SiLU()]
            else:
                layers += [
                    nn.Conv2d(width, width, kernel, padding=kernel // 2, bias=False),
                    _group_norm(width),
                    nn.SiLU(),
                ]
        else:
            if expansion > 1:
                layers += [nn.Conv2d(width, mid, 1, bias=False), _group_norm(mid), nn.SiLU()]
            else:
                mid = width
            layers += [
                nn.Conv2d(mid, mid, kernel, padding=kernel // 2, groups=mid, bias=False),
                _group_norm(mid),
                nn.SiLU(),
            ]
        if se_ratio > 0.0:
            layers.append(_SqueezeExcite(mid, max(1, int(width * se_ratio))))
        layers += [nn.Conv2d(mid, width, 1, bias=False), _group_norm(width)]
        self.body = nn.Sequential(*layers)

    # {"責務": {"forward": "入力に本体の出力を足す"}, "処理": ["body を通す", "入力を足す"], "引数": {"x": "(N, C, H, W)。C は幅（width）"}, "戻り値": {"y": "同じ形"}}
    def forward(self, x: Any) -> Any:
        return x + self.body(x)


# {
#   "責務": {"_SqueezeExcite": "チャンネルごとの重みを局面ごとに求めて掛ける Squeeze-and-Excitation（Issue #399）"},
#   "フィールド": {"gate": "平均・縮小・拡大・sigmoid の層列"}
# }
class _SqueezeExcite(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["全体平均、1x1 縮小、SiLU、1x1 拡大、sigmoid を並べる"], "引数": {"channels": "入力のチャンネル数", "squeezed": "縮小後のチャンネル数"}, "戻り値": []}
    def __init__(self, channels: int, squeezed: int) -> None:
        super().__init__()
        self.gate = nn.Sequential(
            nn.AdaptiveAvgPool2d(1),
            nn.Conv2d(channels, squeezed, 1),
            nn.SiLU(),
            nn.Conv2d(squeezed, channels, 1),
            nn.Sigmoid(),
        )

    # {"責務": {"forward": "入力を重みで掛けて返す"}, "処理": ["gate で重みを求める", "入力に掛ける"], "引数": {"x": "(N, C, H, W)"}, "戻り値": {"y": "同じ形"}}
    def forward(self, x: Any) -> Any:
        return x * self.gate(x)


# {
#   "責務": {"MBConvPV": "解像度を縮小しない MBConv 残差網。方策ヘッドと価値ヘッドを持つ（Issue #399）"},
#   "フィールド": {"stem": "入力の畳み込み", "blocks": "MBConv ブロック列", "policy": "方策ヘッド", "value": "価値ヘッド", "in_shape": "入力の面"}
# }
class MBConvPV(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["stem・ブロック列・2 つのヘッドを作る。盤面は縮小しない"], "引数": {"spec": "ModelSpec（kind が mbconv）"}, "戻り値": []}
    def __init__(self, spec: ModelSpec) -> None:
        super().__init__()
        c, h, w = spec.in_shape
        self.in_shape = spec.in_shape
        self.stem = nn.Sequential(
            nn.Conv2d(c, spec.width, 3, padding=1, bias=False), _group_norm(spec.width), nn.SiLU()
        )
        self.blocks = nn.Sequential(
            *[
                _MBConvBlock(spec.width, spec.expansion, spec.kernel, spec.se_ratio, spec.block)
                for _ in range(spec.depth)
            ]
        )
        self.policy = nn.Sequential(
            nn.Conv2d(spec.width, 8, 1), nn.SiLU(), nn.Flatten(), nn.Linear(8 * h * w, spec.policy_dim)
        )
        self.value = nn.Sequential(
            nn.Conv2d(spec.width, 4, 1),
            nn.SiLU(),
            nn.Flatten(),
            nn.Linear(4 * h * w, 64),
            nn.SiLU(),
            nn.Linear(64, 1),
            nn.Tanh(),
        )

    # {"責務": {"forward": "方策ロジットと価値を返す"}, "処理": ["平坦な入力を面へ戻す", "胴体とヘッドを通す（解像度は 9x9 のまま）"], "引数": {"x": "(N, C*H*W)"}, "戻り値": {"logits": "(N, policy_dim)", "value": "(N,)"}}
    def forward(self, x: Any) -> Tuple[Any, Any]:
        h = self.blocks(self.stem(x.reshape(x.shape[0], *self.in_shape)))
        return self.policy(h), self.value(h)[:, 0]


# {
#   "責務": {"propeller_spec": "大きさの名前から MBConv の ModelSpec を作る（Issue #399）"},
#   "処理": ["大きさの名前を PROPELLER_PRESETS で引く", "幅と深さを入れ、拡張率・カーネル・SE・ブロックを渡す"],
#   "引数": {"size": "S / M / L / XL", "in_shape": "入力の面 (C, H, W)", "policy_dim": "方策の出力次元", "expansion": "拡張率", "kernel": "奇数のカーネル", "se_ratio": "SE の縮小率", "block": "mbconv / fused_mbconv"},
#   "戻り値": {"spec": "ModelSpec"},
#   "エラー": {"ValueError": "未知の大きさ"}
# }
def propeller_spec(
    size: str,
    in_shape: Tuple[int, int, int],
    policy_dim: int,
    expansion: int = 4,
    kernel: int = 3,
    se_ratio: float = 0.25,
    block: str = "mbconv",
) -> ModelSpec:
    if size not in PROPELLER_PRESETS:
        raise ValueError(f"大きさが未知です: {size}（{tuple(PROPELLER_PRESETS)}）")
    preset = PROPELLER_PRESETS[size]
    return ModelSpec(
        "mbconv",
        in_shape,
        policy_dim,
        width=preset["width"],
        depth=preset["depth"],
        expansion=expansion,
        kernel=kernel,
        se_ratio=se_ratio,
        block=block,
    )


# {
#   "責務": {"count_parameters": "ModelSpec のモデルの学習可能な重みの総数を数える。matched-param 比較の前提（Issue #399）"},
#   "処理": ["build_model で作る", "requires_grad の重みの要素数を足す"],
#   "引数": {"spec": "ModelSpec"},
#   "戻り値": {"count": "学習可能な重みの総数（整数）"},
#   "エラー": {"ValueError": "モデルの種類が未知"}
# }
def count_parameters(spec: ModelSpec) -> int:
    model = build_model(spec)
    return sum(p.numel() for p in model.parameters() if p.requires_grad)


# {
#   "責務": {"match_width_to_params": "幅以外を固定した構成で、重み総数が目標に最も近くなる幅を探す。matched-param 比較の前提（Issue #399）"},
#   "処理": ["幅の候補を 8 の倍数で low から high まで作る", "各候補の重み総数を count_parameters で数える", "目標との差が最小の幅を返す（同点は小さい幅）"],
#   "引数": {"template": "幅以外を決めた ModelSpec", "target": "目標の重み総数（正の整数）", "low": "探索する最小幅（8 の倍数）", "high": "探索する最大幅（8 の倍数）"},
#   "戻り値": {"width": "目標に最も近い幅"},
#   "エラー": {"ValueError": "target が正でない、low/high が 8 の倍数でない、low が high より大きい"},
#   "補足": ["low と high の既定値は試験用の初期値。本番の範囲は Issue #399 の microbenchmark 後に決める"]
# }
def match_width_to_params(template: ModelSpec, target: int, low: int = 8, high: int = 256) -> int:
    if target <= 0:
        raise ValueError("target は正の整数である必要があります")
    if low <= 0 or low % 8 != 0 or high % 8 != 0 or low > high:
        raise ValueError("low と high は 8 の倍数で、low は high 以下である必要があります")
    best_diff = None
    best_width = low
    for width in range(low, high + 1, 8):
        diff = abs(count_parameters(replace(template, width=width)) - target)
        if best_diff is None or diff < best_diff:
            best_diff = diff
            best_width = width
    return best_width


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
    if spec.kind == "mbconv":
        return MBConvPV(spec)
    raise ValueError(f"モデルの種類が未知です: {spec.kind}（{KINDS}）")
