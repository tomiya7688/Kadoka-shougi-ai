# タダシサノウタの実行入口: 局面の供給、未学習の評価、学習、checkpoint の保存と再読込、評価を1回で行う。
# 使い方: python3 -m tools.tadashi.run --judge <kadoka_tadashi_judge のパス> --out <出力ディレクトリ> [--loss pg|bce|pg+bce]

from __future__ import annotations

import argparse
import json
import random
from pathlib import Path

from tools.learning_core.device import resolve_device

from .env import EvalOracle, TrainingEnvironment, random_positions
from .evaluate import evaluate
from .match import MAX_PLIES_DEFAULT, SAFE_ATTEMPTS_DEFAULT, play_game, summarize_match, write_telemetry
from .suites import counterfactual_pairs, flip_accuracy, rule_coverage, synthetic_positions
from .trainer import LOSS_KINDS, TrainConfig, load_checkpoint, reset_policy, save_checkpoint, train, write_metrics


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
    parser.add_argument("--device", default=None, help="auto・cpu・gpu（省略時は KADOKA_DEVICE か auto）")
    parser.add_argument("--loss", default="bce", choices=LOSS_KINDS)
    parser.add_argument("--capture-bias", type=float, default=0.0, help="局面供給で捕獲を優先する確率（環境側の分布）")
    parser.add_argument("--variant", default="tadashi_sanouta_v1", choices=("tadashi_sanouta_v1", "pure_legality_learning_v1"))
    parser.add_argument("--games", type=int, default=8, help="raw・safe の対局数（観測のみ）")
    parser.add_argument("--safe-attempts", type=int, default=SAFE_ATTEMPTS_DEFAULT)
    parser.add_argument("--max-plies", type=int, default=MAX_PLIES_DEFAULT)
    parser.add_argument("--pairs-per-position", type=int, default=4)
    parser.add_argument("--synthetic", type=int, default=16, help="OOD（手続き生成）局面の数")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--steps", type=int, default=TrainConfig.steps)
    parser.add_argument("--positions-per-step", type=int, default=TrainConfig.positions_per_step)
    parser.add_argument("--samples-per-position", type=int, default=TrainConfig.samples_per_position)
    parser.add_argument("--learning-rate", type=float, default=TrainConfig.learning_rate)
    parser.add_argument("--width", type=int, default=TrainConfig.width)
    parser.add_argument("--depth", type=int, default=TrainConfig.depth)
    parser.add_argument("--train-positions", type=int, default=32)
    parser.add_argument("--eval-positions", type=int, default=16)
    parser.add_argument("--plies", type=int, default=20)
    parser.add_argument("--eval-samples", type=int, default=256)
    parser.add_argument("--topk", type=int, default=256)
    parser.add_argument("--from-checkpoint", default=None, help="学習せず、この checkpoint を評価・検査する（学習曲線は同じ場所の metrics.json から引く）")
    return parser.parse_args(argv)


# {
#   "責務": {"evaluate_suites": "評価専用の検査（反事実・未見局面・規則の網羅・対局の観測）を、モデルについて実行する"},
#   "処理": ["反事実ペアの合否反転の正答率を測る", "手続き生成の未見局面で評価する", "規則の網羅を数える", "raw と safe の対局を指定数だけ指す"],
#   "引数": {"device": "learning_core の Device", "model": "評価するモデル", "oracle": "評価専用の審判", "judge_env": "二値だけの審判", "eval_positions": "評価局面", "synthetic": "未見局面", "args": "実行時の引数", "rng": "乱数生成器", "telemetry": "提案記録の追加先"},
#   "戻り値": {"suites": "counterfactual・ood・coverage・match を含む辞書"},
#   "補足": ["対局の勝敗は観測のみで、学習には使わない"]
# }
def evaluate_suites(device, model, oracle, judge_env, eval_positions, synthetic, args, rng, telemetry) -> dict:
    pairs = counterfactual_pairs(oracle, eval_positions, args.pairs_per_position, rng)
    result = {
        "counterfactual": flip_accuracy(device, model, pairs, args.topk),
        "ood": evaluate(device, model, synthetic, oracle, args.eval_samples, args.topk, args.seed) if synthetic else None,
        "coverage": {
            "eval": rule_coverage(oracle, eval_positions),
            "ood": rule_coverage(oracle, synthetic) if synthetic else None,
        },
    }
    games = {}
    for mode, attempts in (("raw", 1), ("safe", args.safe_attempts)):
        records = []
        rows = [play_game(device, model, oracle, judge_env, mode, attempts, args.max_plies, rng, records, g) for g in range(args.games)]
        games[mode] = summarize_match(rows, records)
        telemetry.extend(records)
    result["match"] = games
    return result


# {
#   "責務": {"main": "局面の供給から学習・評価・検査・checkpoint 再読込までを1回実行し、結果を JSON で残す"},
#   "処理": ["審判の窓口を開く", "学習用・評価用・未見の局面を作る", "未学習モデルを評価する", "学習して学習曲線を得る", "checkpoint を保存して読み直し、同じ重みか確かめる", "学習後のモデルを評価し、検査群を実行する", "JSON と提案記録を書いて窓口を閉じる"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード（0 は成功）"},
#   "副作用": {"ファイル": "出力ディレクトリに checkpoint・metrics.json・telemetry.jsonl を書く"}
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
        loss=args.loss,
        width=args.width,
        depth=args.depth,
    )
    device = resolve_device(args.device)
    oracle = EvalOracle(args.judge)
    train_env = TrainingEnvironment(args.judge)
    telemetry: list = []
    try:
        # 学習用・評価用・未見の局面は別の乱数列から作り、評価は学習に使わなかった局面で行う
        train_positions = random_positions(oracle, args.train_positions, args.plies, random.Random(args.seed), args.capture_bias)
        eval_positions = random_positions(oracle, args.eval_positions, args.plies, random.Random(args.seed + 1000), args.capture_bias)
        synthetic = synthetic_positions(oracle, args.synthetic, random.Random(args.seed + 2000), 2, 30) if args.synthetic else []

        model = reset_policy(args.seed, device, config)
        untrained = {
            "eval": evaluate(device, model, eval_positions, oracle, args.eval_samples, args.topk, args.seed),
            "ood": evaluate(device, model, synthetic, oracle, args.eval_samples, args.topk, args.seed) if synthetic else None,
        }

        if args.from_checkpoint:
            # 学習済みの checkpoint を読むだけにする（同じ条件での再評価）
            checkpoint = Path(args.from_checkpoint)
            previous = Path(args.from_checkpoint).parent / "metrics.json"
            curve = json.loads(previous.read_text(encoding="utf-8")).get("curve", []) if previous.exists() else []
            optimizer = None
        else:
            curve, optimizer = train(device, model, train_env, train_positions, config)
            checkpoint = save_checkpoint(out / "tadashi_checkpoint.pt", device, model, optimizer, config)

        reloaded, _meta = load_checkpoint(checkpoint, device, config)
        same = all(
            device.torch.equal(a.cpu(), b.cpu())
            for a, b in zip(model.state_dict().values(), reloaded.state_dict().values())
        ) if not args.from_checkpoint else None

        eval_records: list = []
        trained = {
            "eval": evaluate(device, reloaded, eval_positions, oracle, args.eval_samples, args.topk, args.seed, eval_records),
            "ood": evaluate(device, reloaded, synthetic, oracle, args.eval_samples, args.topk, args.seed) if synthetic else None,
        }
        suites = evaluate_suites(device, reloaded, oracle, train_env, eval_positions, synthetic, args, random.Random(args.seed + 3000), telemetry)
        suites["coverage"]["train"] = rule_coverage(oracle, train_positions)
    finally:
        train_env.close()
        oracle.close()

    write_telemetry(out / "telemetry.jsonl", telemetry)
    write_telemetry(out / "telemetry_eval.jsonl", eval_records)
    write_metrics(out / "metrics.json", {
        "issue": 318,
        "variant": args.variant,
        "device": device.describe(),
        "gpu_status": "GPU 未確認（CUDA が使えないため CPU）" if device.name == "cpu" else "GPU を使用",
        "config": {
            "steps": config.steps,
            "positions_per_step": config.positions_per_step,
            "samples_per_position": config.samples_per_position,
            "learning_rate": config.learning_rate,
            "seed": config.seed,
            "loss": config.loss,
            "width": config.width,
            "depth": config.depth,
            "plies": args.plies,
            "capture_bias": args.capture_bias,
            "train_positions": args.train_positions,
            "eval_positions": args.eval_positions,
            "synthetic": args.synthetic,
            "eval_samples": args.eval_samples,
            "topk": args.topk,
            "games": args.games,
            "safe_attempts": args.safe_attempts,
            "max_plies": args.max_plies,
        },
        "checkpoint": str(checkpoint),
        "checkpoint_roundtrip_equal": same,
        "from_checkpoint": args.from_checkpoint,
        "untrained": untrained,
        "trained": trained,
        "suites": suites,
        "curve": curve,
    })
    return 0 if same is not False else 1


if __name__ == "__main__":
    raise SystemExit(main())
