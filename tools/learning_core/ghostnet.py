"""Board-GhostNet（Issue #401）の PyTorch 版。C++ の tools/ghost_net と同じ構造で、学習と GPU 測定に使う。

forward は学習基盤の契約どおり (policy_logits, value) を返し、value は WDL の勝ち - 負け。
export_parameters は BatchNorm を畳み込んで C++ の load_parameters と同じ順の float32 列にする。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, List, Tuple

import torch
from torch import nn


# {
#   "責務": {"GhostNetConfig": "C++ の BoardGhostNetConfig と同じ大きさの指定"},
#   "フィールド": {
#     "input_channels": "入力面の数", "width": "段の幅", "expand_channels": "expand 後の幅", "blocks": "段数",
#     "ratio": "ghost ratio 1-4", "cheap_kernel": "3 か 5", "spatial_kernel": "0, 3, 5",
#     "se_reduction": "0 は SE なし", "policy_channels": "policy の面数", "value_hidden": "value の中間幅"
#   },
#   "補足": ["既定値は実測前の仮の値（Issue #401）"]
# }
@dataclass(frozen=True)
class GhostNetConfig:
    input_channels: int = 32  # 仮の値 #401
    width: int = 24  # 仮の値 #401
    expand_channels: int = 48  # 仮の値 #401
    blocks: int = 3  # 仮の値 #401
    ratio: int = 2  # 仮の値 #401
    cheap_kernel: int = 3  # 仮の値 #401
    spatial_kernel: int = 0  # 仮の値 #401
    se_reduction: int = 0  # 仮の値 #401
    policy_channels: int = 8  # 仮の値 #401
    value_hidden: int = 32  # 仮の値 #401


# {
#   "責務": {"_conv_bn": "同サイズの畳み込みと BatchNorm の組を作る"},
#   "処理": ["バイアスなしの Conv2d と BatchNorm2d を並べる"],
#   "引数": {"cin": "入力数", "cout": "出力数", "k": "一辺", "groups": "group 数"},
#   "戻り値": {"module": "nn.Sequential"}
# }
def _conv_bn(cin: int, cout: int, k: int, groups: int = 1) -> nn.Sequential:
    return nn.Sequential(nn.Conv2d(cin, cout, k, padding=k // 2, groups=groups, bias=False), nn.BatchNorm2d(cout))


# {
#   "責務": {"GhostModule": "primary 1x1 と depthwise の cheap op を連結する"},
#   "フィールド": {"primary": "intrinsic を作る層", "cheap": "ghost を作る層（ghost が無ければ None）", "sources": "ghost ごとの元の intrinsic 番号"}
# }
class GhostModule(nn.Module):
    # {
    #   "責務": {"__init__": "層を作る"},
    #   "処理": ["intrinsic を ceil(out / ratio) にする", "ghost g の元を g // (ratio - 1) にする"],
    #   "引数": {"cin": "入力数", "cout": "出力数", "ratio": "ghost ratio", "kernel": "cheap の一辺", "relu": "ReLU を掛けるか"},
    #   "戻り値": []
    # }
    def __init__(self, cin: int, cout: int, ratio: int, kernel: int, relu: bool) -> None:
        super().__init__()
        intrinsic = (cout + ratio - 1) // ratio
        ghost = cout - intrinsic
        self.relu = relu
        self.ghost_count = ghost
        self.primary = _conv_bn(cin, intrinsic, 1)
        self.cheap = _conv_bn(ghost, ghost, kernel, ghost) if ghost else None
        self.register_buffer("sources", torch.tensor([g // (ratio - 1) for g in range(ghost)], dtype=torch.long))

    # {
    #   "責務": {"forward": "intrinsic と ghost を連結して返す"},
    #   "処理": ["primary を通す", "intrinsic_only なら ghost を 0 にする", "それ以外は元の intrinsic に cheap を掛ける"],
    #   "引数": {"x": "(N, cin, 9, 9)", "intrinsic_only": "ghost を切るか"},
    #   "戻り値": {"y": "(N, cout, 9, 9)"}
    # }
    def forward(self, x: Any, intrinsic_only: bool = False) -> Any:
        a = self.primary(x)
        a = torch.relu(a) if self.relu else a
        if self.cheap is None:
            return a
        if intrinsic_only:
            b = a.new_zeros(a.shape[0], self.ghost_count, 9, 9)
        else:
            b = self.cheap(a.index_select(1, self.sources))
            b = torch.relu(b) if self.relu else b
        return torch.cat([a, b], dim=1)


# {
#   "責務": {"GhostBottleneck": "expand、任意の depthwise と SE、project、残差"},
#   "フィールド": {"expand": "expand 側", "spatial": "任意の depthwise", "se": "任意の SE の 2 層", "project": "project 側"}
# }
class GhostBottleneck(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["設定に応じて層を並べる"], "引数": {"c": "設定"}, "戻り値": []}
    def __init__(self, c: GhostNetConfig) -> None:
        super().__init__()
        mid = c.expand_channels
        self.expand = GhostModule(c.width, mid, c.ratio, c.cheap_kernel, True)
        self.spatial = _conv_bn(mid, mid, c.spatial_kernel, mid) if c.spatial_kernel else None
        self.se = None
        if c.se_reduction:
            r = max(1, mid // c.se_reduction)
            self.se = nn.ModuleList([nn.Linear(mid, r), nn.Linear(r, mid)])
        self.project = GhostModule(mid, c.width, c.ratio, c.cheap_kernel, False)

    # {
    #   "責務": {"forward": "残差つきで段を通す"},
    #   "処理": ["expand", "depthwise", "SE（hard sigmoid）", "project", "入力を足す"],
    #   "引数": {"x": "(N, width, 9, 9)", "intrinsic_only": "ghost を切るか"},
    #   "戻り値": {"y": "同じ形"}
    # }
    def forward(self, x: Any, intrinsic_only: bool = False) -> Any:
        h = self.expand(x, intrinsic_only)
        if self.spatial is not None:
            h = self.spatial(h)
        if self.se is not None:
            gate = self.se[1](torch.relu(self.se[0](h.mean(dim=(2, 3)))))
            h = h * torch.clamp(gate / 6.0 + 0.5, 0.0, 1.0)[:, :, None, None]
        return x + self.project(h, intrinsic_only)


# {
#   "責務": {"BoardGhostNet": "stem、GhostBottleneck の列、Policy と WDL Value の Head（9x9 のまま）"},
#   "フィールド": {"config": "設定", "stem": "3x3 stem", "blocks": "段の列", "policy": "1x1 conv", "fc1": "value 中間", "fc2": "WDL の 3 出力"}
# }
class BoardGhostNet(nn.Module):
    # {"責務": {"__init__": "層を作る"}, "処理": ["設定を検査する", "stem、段、Head を作る"], "引数": {"config": "設定"}, "戻り値": [], "エラー": {"ValueError": "ratio か kernel が範囲外"}}
    def __init__(self, config: GhostNetConfig) -> None:
        super().__init__()
        if config.ratio not in (1, 2, 3, 4) or config.cheap_kernel not in (3, 5) or config.spatial_kernel not in (0, 3, 5):
            raise ValueError("ratio は 1-4、cheap_kernel は 3 か 5、spatial_kernel は 0, 3, 5 にします")
        self.config = config
        self.stem = _conv_bn(config.input_channels, config.width, 3)
        self.blocks = nn.ModuleList([GhostBottleneck(config) for _ in range(config.blocks)])
        self.policy = nn.Conv2d(config.width, config.policy_channels, 1)
        self.fc1 = nn.Linear(config.width, config.value_hidden)
        self.fc2 = nn.Linear(config.value_hidden, 3)

    # {
    #   "責務": {"forward_wdl": "policy と WDL の logit を返す（WDL 目標の学習用）"},
    #   "処理": ["stem と段を通す", "Head を通す"],
    #   "引数": {"x": "(N, C*81) か (N, C, 9, 9)", "intrinsic_only": "ghost を切るか"},
    #   "戻り値": {"policy": "(N, 81*policy_channels)", "wdl": "(N, 3) の logit"}
    # }
    def forward_wdl(self, x: Any, intrinsic_only: bool = False) -> Tuple[Any, Any]:
        h = torch.relu(self.stem(x.reshape(x.shape[0], self.config.input_channels, 9, 9)))
        for block in self.blocks:
            h = block(h, intrinsic_only)
        return self.policy(h).flatten(1), self.fc2(torch.relu(self.fc1(h.mean(dim=(2, 3)))))

    # {
    #   "責務": {"forward": "学習基盤の契約 (logits, value) で返す"},
    #   "処理": ["forward_wdl の WDL を確率にして勝ち - 負けを value にする"],
    #   "引数": {"x": "入力", "intrinsic_only": "ghost を切るか"},
    #   "戻り値": {"logits": "policy", "value": "(N,)"}
    # }
    def forward(self, x: Any, intrinsic_only: bool = False) -> Tuple[Any, Any]:
        logits, wdl = self.forward_wdl(x, intrinsic_only)
        p = torch.softmax(wdl, dim=1)
        return logits, p[:, 0] - p[:, 2]


# {
#   "責務": {"_folded": "Conv と BatchNorm（推論時）を重みとバイアスへ畳み込む"},
#   "処理": ["running 統計から倍率を求める", "重みに掛け、バイアスを作る"],
#   "引数": {"pair": "_conv_bn の Sequential"},
#   "戻り値": {"tensors": "[weight, bias]"}
# }
def _folded(pair: nn.Sequential) -> List[Any]:
    conv, bn = pair[0], pair[1]
    scale = bn.weight / torch.sqrt(bn.running_var + bn.eps)
    return [conv.weight * scale[:, None, None, None], bn.bias - bn.running_mean * scale]


# {
#   "責務": {"export_parameters": "C++ の load_parameters と同じ順の 1 次元 float32 にする"},
#   "処理": ["stem、段ごと（expand、spatial、SE、project）、policy、value の順に並べる", "各層は weight、bias の順"],
#   "引数": {"model": "BoardGhostNet"},
#   "戻り値": {"values": "1 次元テンソル（CPU）"}
# }
@torch.no_grad()
def export_parameters(model: BoardGhostNet) -> Any:
    tensors: List[Any] = _folded(model.stem)
    for block in model.blocks:
        tensors += _folded(block.expand.primary)
        if block.expand.cheap is not None:
            tensors += _folded(block.expand.cheap)
        if block.spatial is not None:
            tensors += _folded(block.spatial)
        if block.se is not None:
            tensors += [block.se[0].weight, block.se[0].bias, block.se[1].weight, block.se[1].bias]
        tensors += _folded(block.project.primary)
        if block.project.cheap is not None:
            tensors += _folded(block.project.cheap)
    for layer in (model.policy, model.fc1, model.fc2):
        tensors += [layer.weight, layer.bias]
    return torch.cat([t.detach().cpu().float().reshape(-1) for t in tensors])
