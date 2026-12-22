"""World Model の学習コマンド（JSON Lines を読み、チェックポイントと履歴を書く）。

実行例: python3 tools/world_model_planning/learning/train.py --data 窓.jsonl --obs-dim 8 --action-dim 4 --out 重み.pt
GPU は learning_core の device 選択に従う（auto なら GPU、無ければ CPU）。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / "tools"))

from checkpoint import save_checkpoint  # noqa: E402
from dataset import load_windows  # noqa: E402
from learning_core.device import resolve_device  # noqa: E402
from trainer import TrainConfig, train  # noqa: E402
from world_model import WorldModel, WorldModelSpec  # noqa: E402


# {
#   "責務": {"parse_args": "学習コマンドの引数を読む"},
#   "処理": ["1: データ・次元・学習設定・出力先を定義する", "2: 引数を解析して返す"],
#   "引数": {"argv": "引数の列（None なら sys.argv）"},
#   "戻り値": {"args": "解析結果の Namespace"}
# }
def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="World Model の unroll 学習")
    parser.add_argument("--data", required=True, help="JSON Lines の窓データ")
    parser.add_argument("--obs-dim", type=int, required=True)
    parser.add_argument("--action-dim", type=int, required=True)
    parser.add_argument("--latent-dim", type=int, default=64)
    parser.add_argument("--hidden", type=int, default=128)
    parser.add_argument("--unroll", type=int, default=5)
    parser.add_argument("--epochs", type=int, default=20)
    parser.add_argument("--batch-size", type=int, default=32)
    parser.add_argument("--learning-rate", type=float, default=1e-3)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--device", default=None, help="auto / cpu / gpu（既定は環境変数 KADOKA_DEVICE か auto）")
    parser.add_argument("--out", required=True, help="チェックポイントの保存先")
    return parser.parse_args(argv)


# {
#   "責務": {"main": "引数の設定で窓を読み、学習し、チェックポイントと履歴を書く"},
#   "処理": [
#     "1: 仕様と学習設定を作る",
#     "2: デバイスを決め、窓データを読む",
#     "3: モデルを学習し、チェックポイントと履歴（JSON）を書く",
#     "4: 使ったデバイスの記録を標準出力に出す"
#   ],
#   "引数": {"argv": "引数の列（None なら sys.argv）"},
#   "戻り値": {"status": "終了コード（成功なら 0）"},
#   "副作用": ["--out にチェックポイントを書き、その隣に履歴の JSON を書く", "標準出力に結果を出す"],
#   "エラー": {"ValueError": "データ・設定が形式に合わない（呼び出し側で終了させる）"}
# }
def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    spec = WorldModelSpec(
        obs_dim=args.obs_dim,
        action_dim=args.action_dim,
        latent_dim=args.latent_dim,
        hidden=args.hidden,
    )
    config = TrainConfig(
        unroll=args.unroll,
        epochs=args.epochs,
        batch_size=args.batch_size,
        learning_rate=args.learning_rate,
        seed=args.seed,
    )
    device = resolve_device(args.device)
    windows = load_windows(args.data, spec, config.unroll)
    model = WorldModel(spec)
    history = train(model, windows, config, device.torch_device)
    save_checkpoint(args.out, model)
    history_path = Path(args.out).with_suffix(".history.json")
    history_path.write_text(json.dumps(history, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({"device": device.describe(), "windows": len(windows), "epochs": len(history)},
                     ensure_ascii=False))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ValueError as error:
        print(f"学習できません: {error}", file=sys.stderr)
        sys.exit(2)
