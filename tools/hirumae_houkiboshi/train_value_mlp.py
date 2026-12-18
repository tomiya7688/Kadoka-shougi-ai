#!/usr/bin/env python3
"""真昼のほうき星（#308）の分布 Value を、小さな多層パーセプトロン（NN）で学習し、線形モデルと比べる CLI。

入力は usi_match の games.jsonl（複数可）。train_value.py と同じ分け方（局単位の train・valid・test）を使う。
NN は PyTorch（CPU）で学習する。GPU が無い環境の代替で、結果の報告には実行先（cpu）を残す。
線形モデルとの比較は、同じ分け方と同じ目標値（two-hot の交差エントロピー）で行う。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Optional

import numpy as np
import torch
from torch import nn

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402
import train_value as tv  # noqa: E402

# 既定の隠れ層の幅と学習の設定（valid の交差エントロピーで早期終了する）。
DEFAULT_HIDDEN = 64
DEFAULT_EPOCHS = 300
DEFAULT_LEARNING_RATE = 1e-3
DEFAULT_WEIGHT_DECAY = 1e-4
DEFAULT_BATCH = 256
DEFAULT_REPORT = HERE / "reports" / "value_mlp_v1_report.json"


class MlpError(ValueError):
    pass


# {
#   "責務": {"make_splits": "学習・校正・比較に使う train・valid・test の局単位の分けを作る（train_value と同じ規則）"},
#   "処理": ["holdout が無ければ全局を比率で分ける", "holdout があれば、その局を test にして残りを train・valid に分ける"],
#   "引数": {"paths": "games.jsonl のパス列", "seed": "分けの seed", "holdout": "相手をずらした評価に使う局のファイル（省略可）"},
#   "戻り値": {"splits": "name から (x, y) の組への辞書（train・valid・test）"},
#   "エラー": {"MlpError": "局が少ない、または分けた集合が空の時に送出される"}
# }
def make_splits(paths: list[Path], seed: int, holdout: Optional[Path]) -> dict[str, tuple[np.ndarray, np.ndarray]]:
    records: list[dict[str, Any]] = []
    for path in paths:
        records.extend(gr.load_games(path))
    if len(records) < 10:
        raise MlpError("局の数が少なすぎます（10 局以上が必要です）")
    if holdout is None:
        raw = gr.build_dataset(records, seed=seed)
    else:
        held = gr.load_games(holdout)
        rest: list[dict[str, Any]] = []
        for path in paths:
            if Path(path).resolve() != Path(holdout).resolve():
                rest.extend(gr.load_games(path))
        if not held or not rest:
            raise MlpError("holdout の局と残りの局の両方が必要です")
        rest_games = gr.featurize(rest)
        groups = gr.split_indices(len(rest_games), seed, (0.85, 0.15))
        raw = {
            "train": gr.stack(rest_games, groups["train"]),
            "valid": gr.stack(rest_games, groups["valid"]),
            "test": gr.build_dataset(held, seed=seed)["train"],
        }
    splits = {name: (x, y) for name, (x, y, _) in raw.items()}
    for name in ("train", "valid", "test"):
        if splits[name][0].shape[0] == 0:
            raise MlpError(f"{name} が空です")
    return splits


# {
#   "責務": {"fit_mlp": "NN（隠れ層 1 つ）を train で学習し、valid の交差エントロピーが最小の重みを返す"},
#   "処理": [
#     "train の平均と標準偏差で入力を標準化する",
#     "各エポックで two-hot の交差エントロピーを最小化する（Adam）",
#     "valid の交差エントロピーが最小のエポックの重みを保持する"
#   ],
#   "引数": {
#     "train": "(x, y) の組",
#     "valid": "(x, y) の組",
#     "hidden": "隠れ層の幅",
#     "epochs": "最大のエポック数",
#     "seed": "乱数の seed"
#   },
#   "戻り値": {"result": "モデル（torch.nn.Module）、標準化の統計量、valid の最良の交差エントロピー、最良のエポック"},
#   "副作用": ["torch の乱数の状態を seed で固定する"],
#   "エラー": {"MlpError": "入力の次元が 0 の時に送出される"}
# }
def fit_mlp(train: tuple[np.ndarray, np.ndarray], valid: tuple[np.ndarray, np.ndarray], hidden: int, epochs: int,
            seed: int) -> dict[str, Any]:
    x_tr, y_tr = train
    x_va, y_va = valid
    if x_tr.shape[1] == 0:
        raise MlpError("特徴量の次元が 0 です")
    torch.manual_seed(seed)
    mean = x_tr.mean(axis=0)
    scale = x_tr.std(axis=0)
    scale[scale == 0.0] = 1.0
    xt = torch.tensor((x_tr - mean) / scale, dtype=torch.float32)
    tt = torch.tensor(ln._two_hot(y_tr), dtype=torch.float32)
    xv = torch.tensor((x_va - mean) / scale, dtype=torch.float32)
    tv_target = torch.tensor(ln._two_hot(y_va), dtype=torch.float32)

    net = nn.Sequential(nn.Linear(x_tr.shape[1], hidden), nn.ReLU(), nn.Linear(hidden, ln.SUPPORT_SIZE))
    optimizer = torch.optim.Adam(net.parameters(), lr=DEFAULT_LEARNING_RATE, weight_decay=DEFAULT_WEIGHT_DECAY)
    generator = torch.Generator().manual_seed(seed)
    best_loss = float("inf")
    best_epoch = -1
    best_state: Optional[dict[str, torch.Tensor]] = None
    for epoch in range(epochs):
        net.train()
        order = torch.randperm(xt.shape[0], generator=generator)
        for start in range(0, xt.shape[0], DEFAULT_BATCH):
            idx = order[start:start + DEFAULT_BATCH]
            logp = torch.log_softmax(net(xt[idx]), dim=1)
            loss = -(tt[idx] * logp).sum(dim=1).mean()
            optimizer.zero_grad()
            loss.backward()
            optimizer.step()
        net.eval()
        with torch.no_grad():
            valid_loss = float(-(tv_target * torch.log_softmax(net(xv), dim=1)).sum(dim=1).mean())
        if valid_loss < best_loss:
            best_loss = valid_loss
            best_epoch = epoch
            best_state = {k: v.detach().clone() for k, v in net.state_dict().items()}
    if best_state is None:
        raise MlpError("学習できませんでした")
    net.load_state_dict(best_state)
    net.eval()
    return {"net": net, "mean": mean, "scale": scale, "valid_loss": best_loss, "best_epoch": best_epoch}


# {
#   "責務": {"predict_mlp": "学習した NN で、入力の支持点の確率を求める"},
#   "処理": ["標準化する", "NN の出力に softmax を掛ける"],
#   "引数": {"fitted": "fit_mlp の戻り値", "x": "入力（局面 × 次元）"},
#   "戻り値": {"probs": "局面 × 支持点の確率"},
#   "副作用": ["なし"],
#   "エラー": {"MlpError": "なし"}
# }
def predict_mlp(fitted: dict[str, Any], x: np.ndarray) -> np.ndarray:
    xt = torch.tensor((x - fitted["mean"]) / fitted["scale"], dtype=torch.float32)
    with torch.no_grad():
        return torch.softmax(fitted["net"](xt), dim=1).numpy().astype(np.float64)


# {
#   "責務": {"evaluate": "確率の行列を、交差エントロピーと勝率の校正（Brier・ECE）で測る"},
#   "処理": ["two-hot の目標値との交差エントロピーを求める", "期待勝率（勝ち確率）を求め、結果の 0/0.5/1 と比べる"],
#   "引数": {"probs": "局面 × 支持点の確率", "y": "目標値（-1〜1、手番側の視点）"},
#   "戻り値": {"metrics": "soft_cross_entropy・brier・ece を含む辞書"},
#   "副作用": ["なし"],
#   "エラー": {"CalibrationError": "勝率の計算で入力が不正な時（calibration の検査による）"}
# }
def evaluate(probs: np.ndarray, y: np.ndarray) -> dict[str, float]:
    win = ln.DistValueModel.win_probability(probs)
    outcomes = np.where(y > 0.5, 1.0, np.where(y < -0.5, 0.0, 0.5))
    metrics = tv.win_metrics(win, outcomes)
    metrics["soft_cross_entropy"] = tv.soft_cross_entropy(probs, y)
    return metrics


# {
#   "責務": {"main": "NN と線形モデルを同じ分けで学習・比較し、報告を書き出す"},
#   "処理": ["引数を読む", "局単位の分けを作る", "線形（train_value と同じ既定値）と NN を学習する", "test で比べて報告を書く"],
#   "引数": {"argv": "コマンドライン引数（games.jsonl 群・seed・holdout・出力先）"},
#   "戻り値": {"status": "正常終了なら 0"},
#   "副作用": ["報告ファイルを書く"],
#   "エラー": {"SystemExit": "引数が不正な時"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("games", nargs="+", type=Path)
    parser.add_argument("--seed", type=int, default=ln.DEFAULT_SEED)
    parser.add_argument("--holdout", type=Path, default=None)
    parser.add_argument("--hidden", type=int, default=DEFAULT_HIDDEN)
    parser.add_argument("--epochs", type=int, default=DEFAULT_EPOCHS)
    parser.add_argument("--report", type=Path, default=DEFAULT_REPORT)
    args = parser.parse_args(argv)

    splits = make_splits(args.games, args.seed, args.holdout)
    x_tr, y_tr = splits["train"]
    x_va, y_va = splits["valid"]
    x_te, y_te = splits["test"]

    linear = ln.DistValueModel(x_tr.shape[1], seed=args.seed)
    # 線形の既定の設定（learning_profile.json の候補の下端）。NN との比較の基準。
    linear.fit(x_tr, y_tr, epochs=ln.DEFAULT_EPOCHS, learning_rate=0.1, l2=1e-5)
    linear_test = evaluate(linear.predict_probs(x_te), y_te)

    fitted = fit_mlp((x_tr, y_tr), (x_va, y_va), args.hidden, args.epochs, args.seed)
    mlp_test = evaluate(predict_mlp(fitted, x_te), y_te)

    report = {
        "device": "cpu",
        "note": "GPU が無いため CPU で学習した（#308）。線形と NN は同じ分けと同じ目標値で比べる。",
        "seed": args.seed,
        "holdout": str(args.holdout) if args.holdout else None,
        "sizes": {"train": int(x_tr.shape[0]), "valid": int(x_va.shape[0]), "test": int(x_te.shape[0])},
        "mlp": {"hidden": args.hidden, "best_epoch": fitted["best_epoch"], "valid_loss": fitted["valid_loss"],
                "test": mlp_test},
        "linear": {"test": linear_test},
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    print(json.dumps({"mlp_ce": mlp_test["soft_cross_entropy"], "linear_ce": linear_test["soft_cross_entropy"]}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
