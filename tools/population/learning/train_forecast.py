"""Population Forecast の学習（#325 段10・段11）。

学習器は tools/learning_core（共通学習基盤）の device と trainer を使う。GPU は自動判定し、
無ければ CPU で動かす。出力は C++ の ForecastModel が読むテキスト形式（sakeyoi_forecast_v1）。
学習データは tools/population の kadoka_population_dataset が作る JSON Lines。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

from learning_core.device import resolve_device  # noqa: E402
from learning_core.trainer import save_checkpoint  # noqa: E402

FEATURES = 8
HIDDEN = 32  # #325 仮の値（既定。--hidden で変える）
OUTPUT_SCALE = 10.0  # #325 仮の値（個体数の出力を 10 倍の単位で学習する）
TEST_MODULO = 5  # #325 仮の値（game % 5 == 0 を検証に使う）


# {
#   "責務": "load_rows: 複数の JSON Lines を読み、局単位で学習と検証に分ける",
#   "処理": ["1: ファイルごとに1行ずつ JSON として読む", "2: (ファイル番号, 局番号) を局の識別子にし、識別子が TEST_MODULO の倍数なら検証へ入れる"],
#   "引数": {"paths": "データファイルの列"},
#   "戻り値": "(学習の行, 検証の行)",
#   "副作用": "ファイルを読む",
#   "エラー": "形式が違えば json のエラー"
# }
def load_rows(paths):
    train, test = [], []
    for file_index, path in enumerate(paths):
        with Path(path).open(encoding="utf-8") as handle:
            for line in handle:
                if not line.strip():
                    continue
                row = json.loads(line)
                row["game"] = file_index * 100000 + row["game"]
                (test if row["game"] % TEST_MODULO == 0 else train).append(row)
    return train, test


# {
#   "責務": "load_all: 複数の JSON Lines を全行読む（検証を別データで行うときに使う）",
#   "処理": ["1: ファイルごとに1行ずつ JSON として読む", "2: 局の識別子はファイル番号を含めて付け直す"],
#   "引数": {"paths": "データファイルの列"},
#   "戻り値": "全行のリスト",
#   "副作用": "ファイルを読む",
#   "エラー": "形式が違えば json のエラー"
# }
def load_all(paths):
    rows = []
    for file_index, path in enumerate(paths):
        with Path(path).open(encoding="utf-8") as handle:
            for line in handle:
                if not line.strip():
                    continue
                row = json.loads(line)
                row["game"] = file_index * 100000 + row["game"]
                rows.append(row)
    return rows


# {
#   "責務": "standardize: 学習の行から特徴の平均と標準偏差を求める",
#   "処理": ["1: 特徴ごとに平均を求める", "2: 特徴ごとに標準偏差を求める（0 は 1e-6 に置き換える）"],
#   "引数": {"rows": "学習の行"},
#   "戻り値": "(平均のリスト, 標準偏差のリスト)",
#   "副作用": "なし",
#   "エラー": "なし"
# }
def standardize(rows):
    n = len(rows)
    means = [sum(r["x"][f] for r in rows) / n for f in range(FEATURES)]
    stds = []
    for f in range(FEATURES):
        var = sum((r["x"][f] - means[f]) ** 2 for r in rows) / n
        stds.append(max(var ** 0.5, 1e-6))
    return means, stds


# {
#   "責務": "export_text: 学習したモデルを、正規化と出力の倍率を重みに畳み込んだテキスト形式にする",
#   "処理": ["1: 第1層の重みを標準偏差で割り、平均の分をバイアスへ移す", "2: 個体数の出力（先頭2つ）を OUTPUT_SCALE 倍する", "3: ヘッダ付きの空白区切りにする"],
#   "引数": {"layers": "(重み1, バイアス1, 重み2, バイアス2) の list 形式", "means": "特徴の平均", "stds": "特徴の標準偏差"},
#   "戻り値": "テキスト",
#   "副作用": "なし",
#   "エラー": "なし"
# }
def export_text(layers, means, stds, target="absolute"):
    w1, b1, w2, b2 = layers
    hidden = len(b1)
    new_w1 = [[w1[h][f] / stds[f] for f in range(FEATURES)] for h in range(hidden)]
    new_b1 = [b1[h] - sum(w1[h][f] * means[f] / stds[f] for f in range(FEATURES)) for h in range(hidden)]
    new_w2 = [[w2[o][h] * (OUTPUT_SCALE if o < 2 else 1.0) for h in range(hidden)] for o in range(4)]
    new_b2 = [b2[o] * (OUTPUT_SCALE if o < 2 else 1.0) for o in range(4)]
    numbers = [v for row in new_w1 for v in row] + new_b1 + [v for row in new_w2 for v in row] + new_b2
    version = "sakeyoi_forecast_v2" if target == "residual" else "sakeyoi_forecast_v1"
    head = f"{version} {FEATURES} {hidden}"
    return head + "\n" + " ".join(repr(float(v)) for v in numbers) + "\n"


# {
#   "責務": "main: データを読み、Population Forecast を学習して重みと検証結果を書く",
#   "処理": ["1: 引数を読み、learning_core の device を決める", "2: 学習の行で MLP を学習する", "3: 検証の行で、持続予測（今の値をそのまま使う）と比べる", "4: 重みのテキスト・checkpoint・指標の JSON を出す"],
#   "引数": {"--data": "データファイル", "--out": "出力ディレクトリ", "--epochs": "エポック数（#325 仮の値 30）", "--seed": "乱数の種", "--device": "auto / cpu / gpu"},
#   "戻り値": "0 で成功",
#   "副作用": "出力ディレクトリに書く",
#   "エラー": "データが空なら 1"
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", type=Path, nargs="+", required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--epochs", type=int, default=30)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--device", default="auto")
    parser.add_argument("--target", choices=["absolute", "residual"], default="absolute")
    parser.add_argument("--loss", choices=["mse", "l1"], default="mse")
    parser.add_argument("--hidden", type=int, default=HIDDEN)
    parser.add_argument("--batch", type=int, default=256, help="ミニバッチの大きさ（#325 仮の値）")
    parser.add_argument("--eval", type=Path, nargs="*", default=None,
                        help="指定すると検証は別のデータ（全行）で行う（学習の構成を選ぶ検証と分けるため）")
    args = parser.parse_args(argv)

    train_rows, test_rows = load_rows(args.data)
    if args.eval:
        test_rows = load_all(args.eval)
    if not train_rows or not test_rows:
        print("学習か検証のデータが空です", file=sys.stderr)
        return 1

    device = resolve_device(args.device)
    torch = device.torch
    # 小さい MLP はスレッドを増やすと遅くなる（計測で 1 スレッドが速い）。非正規化数は CPU で極端に遅いため 0 に丸める。
    torch.set_num_threads(1)
    torch.set_flush_denormal(True)
    torch.manual_seed(args.seed)
    means, stds = standardize(train_rows)

    residual = args.target == "residual"

    def tensors(rows):
        x = torch.tensor([[(r["x"][f] - means[f]) / stds[f] for f in range(FEATURES)] for r in rows],
                         dtype=torch.float32, device=device.torch_device)
        # 残差の形式では、出力は現在値からの増減（個体数の単位を OUTPUT_SCALE で割る）。
        own_base = [r["own_t"] if residual else 0 for r in rows]
        enemy_base = [r["enemy_t"] if residual else 0 for r in rows]
        y = torch.tensor([[(r["own_k"] - ob) / OUTPUT_SCALE, (r["enemy_k"] - eb) / OUTPUT_SCALE,
                           r["gain"], r["collapse"]]
                          for r, ob, eb in zip(rows, own_base, enemy_base)],
                         dtype=torch.float32, device=device.torch_device)
        return x, y

    x_train, y_train = tensors(train_rows)
    x_test, y_test = tensors(test_rows)
    model = torch.nn.Sequential(torch.nn.Linear(FEATURES, args.hidden), torch.nn.ReLU(),
                                torch.nn.Linear(args.hidden, 4)).to(device.torch_device)
    opt = torch.optim.AdamW(model.parameters(), lr=1e-3, weight_decay=1e-4)
    mse = torch.nn.MSELoss() if args.loss == "mse" else torch.nn.L1Loss()
    bce = torch.nn.BCEWithLogitsLoss()

    def loss_of(x, y):
        out = model(x)
        return mse(out[:, :2], y[:, :2]) + bce(out[:, 2:], y[:, 2:])

    batch = args.batch
    import time
    started = time.time()
    for epoch in range(args.epochs):
        order = torch.randperm(x_train.shape[0], device=device.torch_device)
        for start in range(0, x_train.shape[0], batch):
            idx = order[start:start + batch]
            opt.zero_grad()
            loss = loss_of(x_train[idx], y_train[idx])
            loss.backward()
            opt.step()
        print(f"epoch {epoch + 1}/{args.epochs} 経過 {time.time() - started:.0f} 秒", file=sys.stderr, flush=True)

    with torch.no_grad():
        out = model(x_test)
        own_base_t = torch.tensor([r["own_t"] for r in test_rows], dtype=torch.float32, device=device.torch_device)
        enemy_base_t = torch.tensor([r["enemy_t"] for r in test_rows], dtype=torch.float32,
                                    device=device.torch_device)
        base_own = own_base_t if residual else 0.0
        base_enemy = enemy_base_t if residual else 0.0
        own_pred = out[:, 0] * OUTPUT_SCALE + base_own
        enemy_pred = out[:, 1] * OUTPUT_SCALE + base_enemy
        own_true = torch.tensor([r["own_k"] for r in test_rows], dtype=torch.float32, device=device.torch_device)
        enemy_true = torch.tensor([r["enemy_k"] for r in test_rows], dtype=torch.float32,
                                  device=device.torch_device)
        own_now = torch.tensor([r["own_t"] for r in test_rows], dtype=torch.float32, device=device.torch_device)
        enemy_now = torch.tensor([r["enemy_t"] for r in test_rows], dtype=torch.float32,
                                 device=device.torch_device)
        model_mae = float(((own_pred - own_true).abs().mean() + (enemy_pred - enemy_true).abs().mean()) / 2)
        persist_mae = float(((own_now - own_true).abs().mean() + (enemy_now - enemy_true).abs().mean()) / 2)
        gain_true = y_test[:, 2]
        collapse_true = y_test[:, 3]
        gain_acc = float(((torch.sigmoid(out[:, 2]) > 0.5).float() == gain_true).float().mean())
        collapse_acc = float(((torch.sigmoid(out[:, 3]) > 0.5).float() == collapse_true).float().mean())
        gain_base = float(max(gain_true.mean(), 1 - gain_true.mean()))
        collapse_base = float(max(collapse_true.mean(), 1 - collapse_true.mean()))

    layers = [
        model[0].weight.detach().cpu().tolist(),
        model[0].bias.detach().cpu().tolist(),
        model[2].weight.detach().cpu().tolist(),
        model[2].bias.detach().cpu().tolist(),
    ]
    args.out.mkdir(parents=True, exist_ok=True)
    text = export_text(layers, means, stds, args.target)
    (args.out / "forecast_model.txt").write_text(text, encoding="utf-8")
    save_checkpoint(args.out / "forecast.ckpt", device, model, opt,
                    {"epochs": args.epochs, "seed": args.seed, "train_rows": len(train_rows),
                     "test_rows": len(test_rows)})
    metrics = {
        "device": device.describe(),
        "config": {"target": args.target, "loss": args.loss, "hidden": args.hidden, "epochs": args.epochs,
                   "data": [str(p) for p in args.data], "eval": [str(p) for p in (args.eval or [])],
                   "seed": args.seed},
        "train_rows": len(train_rows),
        "test_rows": len(test_rows),
        "test_mae_model": model_mae,
        "test_mae_persistence": persist_mae,
        "gain_accuracy_model": gain_acc,
        "gain_accuracy_majority": gain_base,
        "collapse_accuracy_model": collapse_acc,
        "collapse_accuracy_majority": collapse_base,
        "passed_preregistered_rule": model_mae < persist_mae,
    }
    (args.out / "metrics.json").write_text(json.dumps(metrics, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(metrics, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
