"""ヒヒル（Issue #402）の batch1 / まとめ推論のベンチマーク。

`cd tools && python3 -m hihiru.benchmark --device cuda` で JSON を出す。GTX1080 の値はその装置で実行して得る。
探索と結ぶ値（search batching latency、Full の eval/s）は共有探索の接続後に測る。
"""

from __future__ import annotations

import argparse
import json
import platform
import time
from typing import Any, Callable

import torch

from learning_core.hybrid_models import HybridSpec, build_hybrid, count_parameters

from .features import CONTEXT_DIM, IN_SHAPE


# {
#   "責務": {"estimate_macs": "1 局面の積和演算の回数を見積もる（FLOPs はおよそ 2 倍）"},
#   "処理": ["CNN の畳み込みを数える", "Attention の射影・行列積・FFN を数える"],
#   "引数": {"spec": "HybridSpec"},
#   "戻り値": {"macs": "積和演算の回数"},
#   "補足": ["ヘッドと正規化は小さいため含めない"]
# }
def estimate_macs(spec: HybridSpec) -> int:
    c, h, w = spec.in_shape
    squares = h * w
    if spec.context == "broadcast":
        c += spec.context_dim
    macs = 0
    if spec.mode in ("hybrid", "cnn_only"):
        ch = spec.cnn_channels
        macs += 9 * c * ch * squares + spec.cnn_blocks * 2 * 9 * ch * ch * squares
        if ch != spec.dim:
            macs += ch * spec.dim * squares
    else:
        macs += c * spec.dim * squares
    if spec.mode != "cnn_only":
        length = squares + (spec.context == "global_token")
        macs += spec.attn_layers * (12 * spec.dim * spec.dim * length + 2 * length * length * spec.dim)
    return macs


# {
#   "責務": {"_timed_ms": "処理の平均時間をミリ秒で測る"},
#   "処理": ["1 回の空実行の後、装置の同期を挟んで repeats 回を測る"],
#   "引数": {"run": "測る関数", "device": "torch.device", "repeats": "回数"},
#   "戻り値": {"ms": "1 回あたりのミリ秒"}
# }
def _timed_ms(run: Callable[[], Any], device: torch.device, repeats: int) -> float:
    # {"責務": {"sync": "GPU の非同期実行の完了を揃える"}, "処理": ["cuda のときだけ synchronize する"], "引数": {}, "戻り値": []}
    def sync():
        if device.type == "cuda":
            torch.cuda.synchronize(device)

    run()
    sync()
    start = time.perf_counter()
    for _ in range(repeats):
        run()
    sync()
    return (time.perf_counter() - start) * 1000.0 / repeats


# {
#   "責務": {"component_times": "CNN・QKV 射影・注意行列・FFN の時間を batch1 で別々に測る"},
#   "処理": ["CNN を単独で実行する", "1 層目の QKV 射影、注意行列と値の積、FFN をそれぞれ実行し、層数を掛ける"],
#   "引数": {"model": "HybridPV", "x": "入力 (1, 行長)", "device": "装置", "repeats": "回数"},
#   "戻り値": {"times": "{cnn_ms, qkv_ms, attention_matrix_ms, ffn_ms}。無い部分は None"}
# }
def component_times(model: Any, x: Any, device: torch.device, repeats: int) -> dict:
    times = {"cnn_ms": None, "qkv_ms": None, "attention_matrix_ms": None, "ffn_ms": None}
    c, h, w = model.in_shape
    if model.cnn is not None:
        planes = x[:, : c * h * w].reshape(1, c, h, w)
        if model.context == "broadcast":
            planes = torch.cat([planes, x[:, c * h * w :][:, :, None, None].expand(-1, -1, h, w)], dim=1)
        times["cnn_ms"] = _timed_ms(lambda: model.cnn(planes), device, repeats)
    if model.encoder is not None:
        layer = model.encoder.layers[0]
        layers = len(model.encoder.layers)
        attn = layer.self_attn
        tokens = model._embed_tokens(x)
        length, dim = tokens.shape[1], tokens.shape[2]

        # {"責務": {"project": "QKV を射影する"}, "処理": ["学習済みの射影重みで線形変換する"], "引数": {}, "戻り値": {"qkv": "(1, L, 3*dim)"}}
        def project():
            return torch.nn.functional.linear(tokens, attn.in_proj_weight, attn.in_proj_bias)

        q, k, v = (t.reshape(1, length, model.heads, dim // model.heads).transpose(1, 2) for t in project().chunk(3, dim=-1))
        times["qkv_ms"] = layers * _timed_ms(project, device, repeats)
        times["attention_matrix_ms"] = layers * _timed_ms(
            lambda: torch.softmax(q @ k.transpose(-1, -2) / (dim // model.heads) ** 0.5, dim=-1) @ v, device, repeats)
        times["ffn_ms"] = layers * _timed_ms(lambda: layer.linear2(layer.activation(layer.linear1(tokens))), device, repeats)
    return times


# {
#   "責務": {"benchmark": "1 設定の推論性能を測る"},
#   "処理": ["モデルを装置に置く", "batch ごとの推論時間と eval/s を測る", "部分ごとの時間・重み数・積和・VRAM の最大値を記録する"],
#   "引数": {"spec": "HybridSpec", "device": "装置名", "batches": "batch の大きさの列", "repeats": "回数"},
#   "戻り値": {"record": "JSON にできる辞書。探索と結ぶ値は None"}
# }
def benchmark(spec: HybridSpec, device: str = "cpu", batches: tuple = (1, 8, 32), repeats: int = 20) -> dict:
    dev = torch.device(device)
    model = build_hybrid(spec).to(dev).eval()
    row = spec.in_shape[0] * 81 + spec.context_dim
    if dev.type == "cuda":
        torch.cuda.reset_peak_memory_stats(dev)
    record = {
        "spec": spec.to_dict(),
        "device": torch.cuda.get_device_name(dev) if dev.type == "cuda" else platform.processor() or platform.machine(),
        "parameters": count_parameters(model),
        "macs": estimate_macs(spec),
        "batches": {},
        "search_batching_latency_ms": None,
        "full_eval_per_second": None,
    }
    with torch.no_grad():
        for size in batches:
            x = torch.randn(size, row, device=dev)
            ms = _timed_ms(lambda: model(x), dev, repeats)
            record["batches"][str(size)] = {"latency_ms": ms, "eval_per_second": size * 1000.0 / ms}
        record["components"] = component_times(model, torch.randn(1, row, device=dev), dev, repeats)
    record["peak_vram_bytes"] = torch.cuda.max_memory_allocated(dev) if dev.type == "cuda" else None
    return record


# {"責務": {"main": "既定の Hihiru-M 候補を測って JSON を出力する"}, "処理": ["引数を読む", "benchmark を実行して標準出力へ書く"], "引数": {}, "戻り値": []}
def main() -> None:
    parser = argparse.ArgumentParser(description="Hihiru benchmark")
    parser.add_argument("--device", default="cpu")
    parser.add_argument("--repeats", type=int, default=20)
    parser.add_argument("--policy-dim", type=int, default=2187, help="action encoding 確定までの仮の方策次元（Issue #402）")
    args = parser.parse_args()
    spec = HybridSpec(IN_SHAPE, args.policy_dim, context="global_token", context_dim=CONTEXT_DIM)
    print(json.dumps(benchmark(spec, args.device, repeats=args.repeats), ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
