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


# {
#   "責務": {"mac_count": "1 局面の順伝播で畳み込みと全結合の積和数（MAC）を数える"},
#   "処理": [
#     "畳み込みと全結合の層に計数用のフックを付ける",
#     "ダミー入力 1 件で順伝播し、各層の出力要素数と 1 要素あたりの積和数を掛けて足す",
#     "フックを外し、学習・評価のモードを元に戻す"
#   ],
#   "引数": {"model": "対象のモデル（CrystalNet）"},
#   "戻り値": {"macs": "1 局面あたりの積和数（整数）"},
#   "副作用": ["一時的に評価モードにする（終了時に元へ戻す）"],
#   "補足": [
#     "活性化・BN・Flatten は数えない",
#     "FLOPs への換算（1 積和を 2 演算とする）はしない",
#     "遅延と VRAM は計測しない（GPU の実測は #397 の後続単位）"
#   ]
# }
def mac_count(model: CrystalNet) -> int:
    total = [0]
    handles = []
    device = next(model.parameters()).device
    was_training = model.training

    # {"責務": {"_conv_hook": "畳み込みの積和数を足す"}, "処理": ["出力要素数 × 入力チャンネル/グループ × カーネル面積を足す"], "引数": {"module": "畳み込み層", "inputs": "入力", "output": "出力 (1, C, H, W)"}, "戻り値": []}
    def _conv_hook(module: nn.Conv2d, inputs: Tuple[torch.Tensor, ...], output: torch.Tensor) -> None:
        kernel_area = module.kernel_size[0] * module.kernel_size[1]
        total[0] += output[0].numel() * (module.in_channels // module.groups) * kernel_area

    # {"責務": {"_linear_hook": "全結合の積和数を足す"}, "処理": ["出力要素数 × 入力特徴数を足す"], "引数": {"module": "全結合層", "inputs": "入力", "output": "出力 (1, out)"}, "戻り値": []}
    def _linear_hook(module: nn.Linear, inputs: Tuple[torch.Tensor, ...], output: torch.Tensor) -> None:
        total[0] += output[0].numel() * module.in_features

    try:
        for layer in model.modules():
            if isinstance(layer, nn.Conv2d):
                handles.append(layer.register_forward_hook(_conv_hook))
            elif isinstance(layer, nn.Linear):
                handles.append(layer.register_forward_hook(_linear_hook))
        model.eval()
        dummy = torch.zeros(1, IN_CHANNELS, BOARD_SIZE, BOARD_SIZE, device=device)
        with torch.no_grad():
            model(dummy)
    finally:
        for handle in handles:
            handle.remove()
        model.train(was_training)
    return int(total[0])
