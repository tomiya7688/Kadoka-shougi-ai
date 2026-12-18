# タダシサノウタの実行入口: 局面の供給、未学習の評価、学習、checkpoint の保存と再読込、評価を1回で行う。
# 使い方: python3 -m tools.tadashi.run --judge <kadoka_tadashi_judge のパス> --out <出力ディレクトリ>

from __future__ import annotations

import argparse
import random
from pathlib import Path

import torch

from .env import EvalOracle, TrainingEnvironment, random_positions
from .evaluate import evaluate
from .model import select_device
from .trainer import TrainConfig, load_checkpoint, reset_policy, save_checkpoint, train, write_metrics


# {
#   "責務": {"parse_args": "実行時の引数を読む"},
#   "処理": ["審判のパス・出力先・学習設定を受け取る"],
#   "引数": {"argv": "引数の列（None なら実行時の引数）"},
#   "戻り値": {"args": "解析済みの引数"}
# }
def parse_args(argv=None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="タダシサノウタの学習と評価（Issue #318）")
    parser.add_argument("--judge", required=True, help="kadoka_tadashi_judge の実行ファイル")
    parser.add_argument("--out", required=True, help="出力ディレクトリ")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--steps", type=int, default=TrainConfig.steps)
    parser.add_argument("--positions-per-step", type=int, default=TrainConfig.positions_per_step)
    parser.add_argument("--samples-per-position", type=int, default=TrainConfig.samples_per_position)
    parser.add_argument("--learning-rate", type=float, default=TrainConfig.learning_rate)
    parser.add_argument("--train-positions", type=int, default=32)
    parser.add_argument("--eval-positions", type=int, default=16)
    parser.add_argument("--plies", type=int, default=20)
    parser.add_argument("--eval-samples", type=int, default=256)
    return parser.parse_args(argv)


# {
#   "責務": {"main": "局面の供給から学習・評価・checkpoint 再読込までを1回実行し、結果を JSON で残す"},
#   "処理": ["審判の窓口を開く", "学習用と未見の評価用の局面を作る", "未学習モデルを評価する", "学習して学習曲線を得る", "checkpoint を保存して読み直し、同じ重みか確かめる", "学習後のモデルを評価する", "JSON を書いて窓口を閉じる"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード（0 は成功）"},
#   "副作用": {"ファイル": "出力ディレクトリに checkpoint と metrics.json を書く"}
# }
def main(argv=None) -> int:
    args = parse_args(argv)
    out = Path(args.out)
    config = TrainConfig(
        steps=args.steps,
        positions_per_step=args.positions_per_step,
        samples_per_position=args.samples_per_position,
        learning_rate=args.learning_rate,
        seed=args.seed,
    )
    device = select_device()
    oracle = EvalOracle(args.judge)
    train_env = TrainingEnvironment(args.judge)
    try:
        # 学習用と評価用の局面は別の乱数列から作り、評価は学習に使わなかった局面で行う
        train_positions = random_positions(oracle, args.train_positions, args.plies, random.Random(args.seed))
        eval_positions = random_positions(oracle, args.eval_positions, args.plies, random.Random(args.seed + 1000))

        model = reset_policy(args.seed, device)
        untrained = evaluate(model, eval_positions, oracle, device, args.eval_samples, args.seed)

        curve = train(model, train_env, train_positions, config, device)

        checkpoint = save_checkpoint(out / "tadashi_checkpoint.pt", model, config)
        reloaded, _saved_config = load_checkpoint(checkpoint, device)
        same = all(torch.equal(a.cpu(), b.cpu()) for a, b in zip(model.state_dict().values(), reloaded.state_dict().values()))

        trained = evaluate(reloaded, eval_positions, oracle, device, args.eval_samples, args.seed)
    finally:
        train_env.close()
        oracle.close()

    gpu_status = "cuda を使用" if device.type == "cuda" else "GPU 未確認（CUDA が利用できないため CPU で実行）"
    write_metrics(out / "metrics.json", {
        "issue": 318,
        "device": device.type,
        "gpu_status": gpu_status,
        "config": {
            "steps": config.steps,
            "positions_per_step": config.positions_per_step,
            "samples_per_position": config.samples_per_position,
            "learning_rate": config.learning_rate,
            "seed": config.seed,
            "plies": args.plies,
        },
        "checkpoint": str(checkpoint),
        "checkpoint_roundtrip_equal": same,
        "untrained": untrained,
        "trained": trained,
        "curve": curve,
    })
    return 0 if same else 1


if __name__ == "__main__":
    raise SystemExit(main())
