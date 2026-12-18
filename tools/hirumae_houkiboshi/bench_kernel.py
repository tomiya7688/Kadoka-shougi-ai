#!/usr/bin/env python3
"""分布 Value の推論カーネル（スカラー版・AVX2 版）と numpy のベンチマークと照合（#308、D-54）。

使い方: KADOKA_HIRUMAE_KERNEL=<共有ライブラリ> python3 bench_kernel.py [--out report.json]
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path
from typing import Optional

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

import native_kernel  # noqa: E402
from learner import load_checkpoint  # noqa: E402
from manifest import load_manifest  # noqa: E402

HERE = Path(__file__).resolve().parent


# {
#   "責務": {"best_time": "関数を繰り返し実行し、1 回あたりの最短の秒数を返す"},
#   "引数": {"fn": "測る関数", "repeat": "繰り返し回数"},
#   "戻り値": {"seconds": "最短の所要秒数"}
# }
def best_time(fn, repeat: int) -> float:
    best = float("inf")
    for _ in range(repeat):
        started = time.perf_counter()
        fn()
        best = min(best, time.perf_counter() - started)
    return best


# {
#   "責務": {"main": "照合（最大差）と速度を測って JSON にする"},
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"exit_code": "カーネルが無い・不一致なら 1、そうでなければ 0"}
# }
def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args(argv)
    lib = native_kernel.load_kernel()
    if lib is None:
        print("カーネルが見つかりません（環境変数 KADOKA_HIRUMAE_KERNEL を設定してください）", file=sys.stderr)
        return 1
    manifest = load_manifest()
    model, _ = load_checkpoint(HERE.parents[1] / manifest["checkpoints"][0]["path"])
    rng = np.random.default_rng(308)
    report: dict = {"avx2_supported": bool(lib.hirumae_kernel_has_avx2()), "batches": {}}
    worst = 0.0
    for batch in (1, 40, 1000, 20000):
        x = rng.normal(0.0, 1.0, size=(batch, model.feature_dim)) * model.scale + model.mean
        reference = model.predict_probs_numpy(x)
        entry: dict = {}
        for variant in ("scalar", "avx2", "dispatch"):
            try:
                got = native_kernel.predict_probs_native(lib, x, model.mean, model.scale, model.w_cat, model.b_cat, variant)
            except ValueError:
                continue
            diff = float(np.max(np.abs(got - reference)))
            worst = max(worst, diff)
            repeat = 2000 if batch <= 40 else 50
            seconds = best_time(lambda v=variant: native_kernel.predict_probs_native(lib, x, model.mean, model.scale, model.w_cat, model.b_cat, v), repeat)
            entry[variant] = {"max_abs_diff": diff, "us_per_position": round(seconds / batch * 1e6, 4)}
        seconds = best_time(lambda: model.predict_probs_numpy(x), 2000 if batch <= 40 else 50)
        entry["numpy"] = {"us_per_position": round(seconds / batch * 1e6, 4)}
        report["batches"][str(batch)] = entry
    report["worst_abs_diff"] = worst
    text = json.dumps(report, ensure_ascii=False, indent=2)
    print(text)
    if args.out:
        args.out.write_text(text, encoding="utf-8")
    return 0 if worst < 1e-10 else 1


if __name__ == "__main__":
    sys.exit(main())
