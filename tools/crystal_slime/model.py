"""泉のクリスタルスライムの Policy/Value ネットワーク（前活性化の残差タワー）。

入力は (N, 43, 9, 9)。出力は方策のロジット (N, 13689) と勝・分・負のロジット (N, 3)。
幅と深さの値は仮の値で、実測は #397 で行う。
"""

from __future__ import annotations

from typing import Dict, Tuple

import torch
from torch import nn

from .action import POLICY_DIM
from .features import BOARD_SIZE, IN_CHANNELS

# Crystal の 3 階級。幅（チャンネル数）と深さ（残差ブロック数）。すべて仮の値、#397
CRYSTAL_SIZES: Dict[str, Dict[str, int]] = {
    "crystal_s_v1": {"width": 64, "depth": 6},  # 高速・軽量、#397
    "crystal_m_v1": {"width": 128, "depth": 6},  # 標準、#397
    "crystal_l_v1": {"width": 128, "depth": 12},  # 強さ優先、#397
}


# {
#   "責務": {"_PreActBlock": "前活性化の残差ブロック（BN-ReLU-Conv を 2 回と恒等の足し込み）"},
#   "フィールド": {"body": "BN・ReLU・3x3 畳み込みを 2 回並べた層"}
# }
class _PreActBlock(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["前活性化の順に層を並べる"], "引数": {"width": "チャンネル数"}, "戻り値": []}
    def __init__(self, width: int) -> None:
        super().__init__()
        self.body = nn.Sequential(
            nn.BatchNorm2d(width),
            nn.ReLU(),
            nn.Conv2d(width, width, 3, padding=1, bias=False),
            nn.BatchNorm2d(width),
            nn.ReLU(),
            nn.Conv2d(width, width, 3, padding=1, bias=False),
        )

    # {"責務": {"forward": "残差ブロックを通す"}, "処理": ["入力に本体の出力を足す"], "引数": {"x": "(N, C, 9, 9)"}, "戻り値": {"y": "(N, C, 9, 9)"}}
    def forward(self, x: torch.Tensor) -> torch.Tensor:
        return x + self.body(x)


# {
#   "責務": {"CrystalNet": "残差タワーに方策ヘッドと WDL 価値ヘッドを付けたモデル"},
#   "フィールド": {
#     "stem": "入力の畳み込み",
#     "blocks": "残差ブロックの列",
#     "final": "タワーの最後の BN と ReLU",
#     "policy": "方策ヘッド（1x1 畳み込み後に全結合で POLICY_DIM へ）",
#     "value": "WDL ヘッド（1x1 畳み込み後に全結合で 3 へ）"
#   },
#   "補足": ["幅と深さは CRYSTAL_SIZES の値、または試験用の小さな値を使う"]
# }
class CrystalNet(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["入力畳み込み・残差ブロック・2 つのヘッドを作る"], "引数": {"width": "チャンネル数", "depth": "残差ブロック数"}, "戻り値": []}
    def __init__(self, width: int, depth: int) -> None:
        super().__init__()
        if width < 1 or depth < 1:
            raise ValueError("幅と深さは 1 以上にします")
        self.width = width
        self.depth = depth
        self.stem = nn.Sequential(nn.Conv2d(IN_CHANNELS, width, 3, padding=1, bias=False))
        self.blocks = nn.Sequential(*[_PreActBlock(width) for _ in range(depth)])
        self.final = nn.Sequential(nn.BatchNorm2d(width), nn.ReLU())
        cells = BOARD_SIZE * BOARD_SIZE
        self.policy = nn.Sequential(
            nn.Conv2d(width, 8, 1),  # 方策ヘッドの中間の枚数（仮の値、#397）
            nn.ReLU(),
            nn.Flatten(),
            nn.Linear(8 * cells, POLICY_DIM),
        )
        self.value = nn.Sequential(
            nn.Conv2d(width, 4, 1),  # 価値ヘッドの中間の枚数（仮の値、#397）
            nn.ReLU(),
            nn.Flatten(),
            nn.Linear(4 * cells, 64),  # 価値ヘッドの隠れ層の幅（仮の値、#397）
            nn.ReLU(),
            nn.Linear(64, 3),
        )

    # {"責務": {"forward": "方策のロジットと WDL のロジットを返す"}, "処理": ["stem・残差タワー・最後の BN を通す", "2 つのヘッドに渡す"], "引数": {"x": "(N, 43, 9, 9) の float 配列"}, "戻り値": {"policy_logits": "(N, POLICY_DIM)", "wdl_logits": "(N, 3)"}}
    def forward(self, x: torch.Tensor) -> Tuple[torch.Tensor, torch.Tensor]:
        h = self.final(self.blocks(self.stem(x)))
        return self.policy(h), self.value(h)


# {
#   "責務": {"build_model": "幅と深さを指定して CrystalNet を作る"},
#   "処理": ["CrystalNet を作る"],
#   "引数": {"width": "チャンネル数", "depth": "残差ブロック数"},
#   "戻り値": {"model": "CrystalNet"}
# }
def build_model(width: int, depth: int) -> CrystalNet:
    return CrystalNet(width, depth)


# {
#   "責務": {"param_count": "モデルの学習可能なパラメータ数を数える"},
#   "処理": ["requires_grad の要素数を足す"],
#   "引数": {"model": "対象のモデル"},
#   "戻り値": {"count": "パラメータ数"}
# }
def param_count(model: nn.Module) -> int:
    return sum(p.numel() for p in model.parameters() if p.requires_grad)
