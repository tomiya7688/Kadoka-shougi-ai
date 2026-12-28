"""山の上のプロペラスライム（Issue #399）の効率評価の純粋関数。

パラメータ数・乗加算数（MACs）の数え方、パラメータ数を合わせる幅の選び方、
Elo / 時間・MACs・VRAM の比、効率の Pareto frontier を提供する。
学習・実測・探索に依存しないので、実機の計測値を渡せば結果が決まる。
"""

from __future__ import annotations

from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

import torch
from torch import nn

from .models import ModelSpec, propeller_spec

# 純粋参照（Pure/Reference #317）の名前と、MBConv の構成（Issue #399）。SE・ブロック種類だけが異なる。
PURE_REFERENCE_CONFIGS = {
    "pure_board_mbconv_v1": {"block": "mbconv", "se_ratio": 0.0},
    "pure_board_mbconv_se_v1": {"block": "mbconv", "se_ratio": 0.25},
    "pure_board_fused_mbconv_v1": {"block": "fused_mbconv", "se_ratio": 0.0},
}


# {
#   "責務": {"count_parameters": "モデルの全パラメータ数を数える"},
#   "処理": ["各パラメータの要素数を合計する"],
#   "引数": {"model": "nn.Module"},
#   "戻り値": {"count": "パラメータの要素数の合計"}
# }
def count_parameters(model: nn.Module) -> int:
    return int(sum(p.numel() for p in model.parameters()))


# {
#   "責務": {"count_macs": "1 局面（1 サンプル）の推論での乗加算数（MACs）を数える。Conv2d と Linear だけを対象にする（Issue #399）"},
#   "処理": ["Conv2d と Linear に forward hook を付ける", "モデルと同じ device で入力 1 サンプルを流して出力の大きさから MACs を求める", "hook を外す"],
#   "引数": {"model": "forward(x) が (logits, value) を返す nn.Module", "in_features": "1 サンプルの平坦な入力の長さ C*H*W"},
#   "戻り値": {"macs": "1 サンプルあたりの乗加算数。対象層がなければ 0"},
#   "補足": ["活性化・正規化・加算は数えない。実測の wall-clock とは別の指標"]
# }
def count_macs(model: nn.Module, in_features: int) -> int:
    total = [0]
    handles = []

    # {"責務": {"_conv_hook": "Conv2d の MACs を加える"}, "処理": ["出力要素数 * 入力チャンネル / groups * カーネル面積"], "引数": {"module": "Conv2d", "inputs": "入力", "output": "出力"}, "戻り値": []}
    def _conv_hook(module: nn.Module, inputs: Any, output: Any) -> None:
        kh, kw = module.kernel_size
        per_out = (module.in_channels // module.groups) * kh * kw
        total[0] += int(output.numel() // output.shape[0]) * per_out

    # {"責務": {"_linear_hook": "Linear の MACs を加える"}, "処理": ["出力要素数 * 入力幅（1 サンプル分）"], "引数": {"module": "Linear", "inputs": "入力", "output": "出力"}, "戻り値": []}
    def _linear_hook(module: nn.Module, inputs: Any, output: Any) -> None:
        total[0] += int(output.numel() // output.shape[0]) * module.in_features

    for m in model.modules():
        if isinstance(m, nn.Conv2d):
            handles.append(m.register_forward_hook(_conv_hook))
        elif isinstance(m, nn.Linear):
            handles.append(m.register_forward_hook(_linear_hook))
    try:
        was_training = model.training
        model.eval()
        with torch.no_grad():
            first = next(model.parameters(), None)
            model(torch.zeros(1, in_features, device=None if first is None else first.device))
        model.train(was_training)
    finally:
        for h in handles:
            h.remove()
    return total[0]


# {
#   "責務": {"closest_width": "目標のパラメータ数に最も近い幅を候補から選ぶ（Issue #399）"},
#   "処理": ["候補ごとにパラメータ数を求める", "目標との差が最小の幅を選ぶ。同点は小さい幅"],
#   "引数": {"target_params": "目標のパラメータ数", "candidate_widths": "候補の幅の列", "params_of": "幅からパラメータ数を返す関数"},
#   "戻り値": {"choice": "(幅, パラメータ数) の組"},
#   "エラー": {"ValueError": "候補が空"}
# }
def closest_width(
    target_params: int, candidate_widths: Sequence[int], params_of: Callable[[int], int]
) -> Tuple[int, int]:
    if not candidate_widths:
        raise ValueError("候補の幅が空です")
    scored = [(abs(params_of(w) - target_params), w, params_of(w)) for w in sorted(set(candidate_widths))]
    _, width, params = min(scored, key=lambda t: (t[0], t[1]))
    return width, params


# {
#   "責務": {"efficiency_ratios": "Elo を時間・MACs・VRAM で割った効率比を作る（Issue #399）"},
#   "処理": ["分母が正のものだけ比を求める", "分母が 0 以下の比は None にして偽の値を作らない"],
#   "引数": {"elo": "Elo 差", "latency_ms": "batch-1 の推論時間（ms）", "macs": "1 サンプルの MACs", "vram_mb": "VRAM（MB）"},
#   "戻り値": {"ratios": "elo_per_ms / elo_per_gmacs / elo_per_mb の辞書。計測がなければ None"}
# }
def efficiency_ratios(
    elo: float,
    latency_ms: Optional[float],
    macs: Optional[int],
    vram_mb: Optional[float],
) -> Dict[str, Optional[float]]:
    def _ratio(denominator: Optional[float]) -> Optional[float]:
        if denominator is None or denominator <= 0:
            return None
        return elo / denominator

    gmacs = None if macs is None else macs / 1e9
    return {
        "elo_per_ms": _ratio(latency_ms),
        "elo_per_gmacs": _ratio(gmacs),
        "elo_per_mb": _ratio(vram_mb),
    }


# {
#   "責務": {"pareto_frontier": "強さは大きいほど、コストは小さいほど良い候補のうち、他に支配されないものを返す（Issue #399）"},
#   "処理": ["各候補について、強さ以上かつコスト以下で一方が厳密に良い候補があれば除く", "残りを入力の順序のまま返す"],
#   "引数": {"points": "(名前, 強さ, コスト) の列"},
#   "戻り値": {"frontier": "支配されない (名前, 強さ, コスト) の列"}
# }
def pareto_frontier(points: Sequence[Tuple[str, float, float]]) -> List[Tuple[str, float, float]]:
    def _dominates(a: Tuple[str, float, float], b: Tuple[str, float, float]) -> bool:
        better_or_equal = a[1] >= b[1] and a[2] <= b[2]
        strictly = a[1] > b[1] or a[2] < b[2]
        return better_or_equal and strictly

    return [p for p in points if not any(_dominates(q, p) for q in points if q is not p)]


# {
#   "責務": {"pure_reference_spec": "純粋参照の名前から MBConv の ModelSpec を作る（Issue #399）"},
#   "処理": ["名前を PURE_REFERENCE_CONFIGS で引く", "大きさの名前から propeller_spec で幅と深さを決め、SE・ブロックを上書きする"],
#   "引数": {"name": "pure_board_mbconv_v1 / pure_board_mbconv_se_v1 / pure_board_fused_mbconv_v1", "size": "S / M / L / XL", "in_shape": "入力の面 (C, H, W)", "policy_dim": "方策の出力次元"},
#   "戻り値": {"spec": "ModelSpec"},
#   "エラー": {"ValueError": "未知の参照名、または未知の大きさ"}
# }
def pure_reference_spec(name: str, size: str, in_shape: Tuple[int, int, int], policy_dim: int) -> ModelSpec:
    if name not in PURE_REFERENCE_CONFIGS:
        raise ValueError(f"純粋参照の名前が未知です: {name}（{tuple(PURE_REFERENCE_CONFIGS)}）")
    config = PURE_REFERENCE_CONFIGS[name]
    return propeller_spec(
        size,
        in_shape,
        policy_dim,
        se_ratio=config["se_ratio"],
        block=config["block"],
    )
