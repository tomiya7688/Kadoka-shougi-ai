#!/usr/bin/env python3
"""雪の村の死神ユキムラの NNUE 学習の実行本体（Issue #305 完了条件「学習可能なNNUE系モデル」）。

浮動小数の確率的勾配降下で学習し、保存の直前に整数へ量子化する（doc/ai/yuki/YUKIMURA_NNUE_V1.md §3）。
学習前の重みは --init で既存の kadoka.yuki_nnue.v1 を指定できる（矛盾 06 の決定: 直前の採用版を基準にする）。
"""

from __future__ import annotations

import argparse
import itertools
import json
import random
import sys
from pathlib import Path

from yuki_nnue import Network, NnueError, load_network, save_network
from yuki_quantize import (
    FloatNet,
    MixError,
    mix_target,
    parse_mix,
    quantization_error,
    quantize_network,
)
from yuki_train_entry import TrainConfigError, init_network, load_config

EXIT_OK = 0
EXIT_INVALID = 3


# {
#   "責務": {"TrainRunError": "学習の入力の不備（行の形式・分割・初期重みの不一致）を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"TrainRunError": "教師データの読込・分割・学習の引数の検査に失敗したとき送出される"}
# }
class TrainRunError(Exception):
    pass


# {
#   "責務": {"float_from_network": "整数の Network を、学習の出発点の浮動小数の FloatNet にする"},
#   "処理": ["特徴の重みと隠れ層バイアスを qa で割る", "出力重みはそのまま（cp 単位）", "出力バイアスを qa で割る"],
#   "引数": {"network": "出発点の整数の Network"},
#   "戻り値": {"net": "浮動小数の FloatNet"}
# }
def float_from_network(network: Network) -> FloatNet:
    qa = network.qa
    return FloatNet(
        feature_count=network.feature_count,
        hidden_size=network.hidden_size,
        feature_weights=[[w / qa for w in row] for row in network.feature_weights],
        hidden_bias=[b / qa for b in network.feature_bias],
        output_weights=[float(o) for o in network.output_weights],
        output_bias=network.output_bias / qa,
        qa=qa,
    )


# {
#   "責務": {"load_rows": "教師データ（1行1局面の JSONL）を読み、(特徴, 評価値) の組にする"},
#   "処理": ["各行を JSON として読む", "features を範囲内・重複なしで検査する", "mix があれば targets を混合して target にする、なければ target を使う"],
#   "引数": {"path": "教師データのパス", "feature_count": "入力特徴の総数", "mix": "parse_mix の結果（省略時は None）"},
#   "戻り値": {"rows": "(特徴番号の配列, 整数の評価値) の組のリスト"},
#   "エラー": {"TrainRunError": "読めない、形式が不正、または混合できないとき"}
# }
def load_rows(path: Path, feature_count: int, mix: dict[str, int] | None) -> list[tuple[list[int], int]]:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError as error:
        raise TrainRunError(f"教師データを読めません: {path} ({error})") from error
    rows: list[tuple[list[int], int]] = []
    for number, line in enumerate(lines, start=1):
        if not line.strip():
            continue
        try:
            row = json.loads(line)
        except json.JSONDecodeError as error:
            raise TrainRunError(f"教師データの {number} 行目が JSON ではありません") from error
        features = row.get("features") if isinstance(row, dict) else None
        if not isinstance(features, list) or len(set(map(repr, features))) != len(features):
            raise TrainRunError(f"教師データの {number} 行目の features が配列でないか重複しています")
        for feature in features:
            if type(feature) is not int or not (0 <= feature < feature_count):
                raise TrainRunError(f"教師データの {number} 行目の特徴番号が範囲外です: {feature}")
        try:
            if mix is None:
                target = row["target"]
                if type(target) is not int:
                    raise TrainRunError(f"教師データの {number} 行目の target が整数ではありません")
            else:
                target = mix_target(row["targets"], mix)
        except (KeyError, MixError) as error:
            raise TrainRunError(f"教師データの {number} 行目を混合できません: {error}") from error
        rows.append((features, target))
    return rows


# {
#   "責務": {"train": "浮動小数の NNUE を確率的勾配降下で学習し、エポックごとの平均二乗誤差を返す"},
#   "処理": ["seed から決まる順序で局面を並べ替える", "各局面で予測と誤差を求める", "出力層・隠れ層バイアス・該当する特徴の重みを更新する", "エポックの平均二乗誤差を記録する"],
#   "引数": {"net": "更新する FloatNet（副作用で書き換える）", "rows": "学習する (特徴, 評価値) の組", "epochs": "エポック数（1 以上）", "lr": "学習率（正の有限数）", "seed": "並べ替えの seed"},
#   "戻り値": {"losses": "エポックごとの平均二乗誤差（cp^2）"},
#   "副作用": "net の重みとバイアスを書き換える",
#   "エラー": {"TrainRunError": "エポック数・学習率が不正、または局面が空のとき"}
# }
def train(net: FloatNet, rows: list[tuple[list[int], int]], epochs: int, lr: float, seed: int) -> list[float]:
    if epochs < 1:
        raise TrainRunError("epochs は 1 以上です")
    if not (lr > 0 and lr != float("inf")):
        raise TrainRunError("lr は正の有限数です")
    if not rows:
        raise TrainRunError("学習する局面がありません")
    rng = random.Random(seed)
    losses: list[float] = []
    order = list(range(len(rows)))
    for _ in range(epochs):
        rng.shuffle(order)
        total = 0.0
        for index in order:
            features, target = rows[index]
            pre = net._pre(features)
            hidden = [min(max(p, 0.0), 1.0) for p in pre]
            prediction = sum(o * h for o, h in zip(net.output_weights, hidden)) + net.output_bias
            error = prediction - target
            total += error * error
            # 勾配: 出力重みは h、隠れ層は 0<pre<1 のときだけ通す（切り詰めの外は勾配 0）。
            for j, h in enumerate(hidden):
                grad_hidden = error * net.output_weights[j] if 0.0 < pre[j] < 1.0 else 0.0
                net.output_weights[j] -= lr * error * h
                if grad_hidden != 0.0:
                    net.hidden_bias[j] -= lr * grad_hidden
                    for feature in features:
                        net.feature_weights[feature][j] -= lr * grad_hidden
            net.output_bias -= lr * error
        losses.append(total / len(rows))
    return losses


# 目標値を正規化する尺度（cp）。Adam の学習率を目標値の大きさに依存させないために使う。
ADAM_TARGET_SCALE = 1000.0
# 学習基盤（tools/learning_core）の親フォルダを指す環境変数。
LEARNING_CORE_ENV = "KADOKA_LEARNING_CORE_DIR"


# {
#   "責務": {"load_learning_core": "学習基盤 learning_core（device・trainer）を読み込む"},
#   "処理": ["環境変数の親フォルダ、無ければリポジトリの tools を import 経路へ足す", "device と trainer を import する"],
#   "引数": {},
#   "戻り値": {"modules": "(device モジュール, trainer モジュール)"},
#   "エラー": {"TrainRunError": "learning_core または torch を読み込めないとき"}
# }
def load_learning_core():
    import importlib
    import os

    candidates = [os.environ.get(LEARNING_CORE_ENV), str(Path(__file__).resolve().parents[1])]
    for folder in candidates:
        if folder and folder not in sys.path:
            sys.path.append(folder)
    try:
        device = importlib.import_module("learning_core.device")
        trainer = importlib.import_module("learning_core.trainer")
    except ImportError as error:
        raise TrainRunError(
            f"学習基盤 learning_core（と torch）を読み込めません。環境変数 {LEARNING_CORE_ENV} に tools/learning_core の親フォルダを指定し、torch のある python で実行してください: {error}"
        ) from error
    return device, trainer


# {
#   "責務": {"train_adam": "浮動小数の NNUE を学習基盤（learning_core の device と checkpoint、torch の Adam）でミニバッチ学習する。GPU があれば GPU、無ければ CPU へ自動で落とす"},
#   "処理": ["デバイスを resolve_device で選ぶ", "特徴の重みを EmbeddingBag（和）にして隠れ層・出力層とともに torch のパラメータにする", "seed から決まる順序でミニバッチに分ける", "出力を ADAM_TARGET_SCALE で割った単位の平均二乗誤差を Adam で最小化する", "FloatNet へ書き戻す", "checkpoint_dir があればエポックごとに learning_core の save_checkpoint で保存する"],
#   "引数": {"net": "更新する FloatNet（副作用で書き換える）", "rows": "学習する (特徴, 評価値) の組", "epochs": "エポック数（1 以上）", "lr": "学習率（正の有限数）", "seed": "並べ替えと初期化の乱数種", "batch_size": "ミニバッチの局面数（1 以上）", "device_request": "auto・cpu・gpu（None なら環境変数 KADOKA_DEVICE、無ければ auto）", "checkpoint_dir": "チェックポイントの保存先（None なら保存しない）"},
#   "戻り値": {"losses": "エポックごとの平均二乗誤差（cp^2）", "device": "選ばれたデバイスの記録"},
#   "副作用": "net の重みとバイアスを書き換える。checkpoint_dir があればファイルを書く",
#   "エラー": {"TrainRunError": "エポック数・学習率・バッチの大きさが不正、局面が空、または学習基盤を読めないとき"}
# }
def train_adam(
    net: FloatNet,
    rows: list[tuple[list[int], int]],
    epochs: int,
    lr: float,
    seed: int,
    batch_size: int,
    device_request: str | None = None,
    checkpoint_dir: Path | None = None,
) -> tuple[list[float], dict]:
    if epochs < 1 or batch_size < 1:
        raise TrainRunError("epochs と batch_size は 1 以上です")
    if not (lr > 0 and lr != float("inf")):
        raise TrainRunError("lr は正の有限数です")
    if not rows:
        raise TrainRunError("学習する局面がありません")
    device_module, trainer_module = load_learning_core()
    device = device_module.resolve_device(device_request)
    torch = device.torch
    dev = device.torch_device
    scale = ADAM_TARGET_SCALE
    torch.manual_seed(seed)
    weights = torch.nn.EmbeddingBag(net.feature_count, net.hidden_size, mode="sum").to(dev)
    with torch.no_grad():
        weights.weight.copy_(torch.tensor(net.feature_weights, dtype=torch.float32))
    hidden_bias = torch.nn.Parameter(torch.tensor(net.hidden_bias, dtype=torch.float32, device=dev))
    out_weights = torch.nn.Parameter(torch.tensor(net.output_weights, dtype=torch.float32, device=dev) / scale)
    out_bias = torch.nn.Parameter(torch.tensor([net.output_bias], dtype=torch.float32, device=dev) / scale)
    module = torch.nn.ParameterDict({"hb": hidden_bias, "ow": out_weights, "ob": out_bias})
    module.add_module("emb", weights)
    params = list(module.parameters())
    opt = torch.optim.Adam(params, lr=lr)
    rng = random.Random(seed)
    order = list(range(len(rows)))
    losses: list[float] = []
    for epoch in range(epochs):
        rng.shuffle(order)
        total = 0.0
        for begin in range(0, len(order), batch_size):
            batch = [rows[i] for i in order[begin : begin + batch_size]]
            flat = torch.tensor([f for feats, _ in batch for f in feats], dtype=torch.long, device=dev)
            offsets = torch.tensor([0] + list(itertools.accumulate(len(feats) for feats, _ in batch))[:-1], dtype=torch.long, device=dev)
            target = torch.tensor([t for _, t in batch], dtype=torch.float32, device=dev) / scale
            pre = weights(flat, offsets) + hidden_bias
            hidden = torch.clamp(pre, 0.0, 1.0)
            prediction = hidden @ out_weights + out_bias[0]
            error = prediction - target
            loss = (error**2).mean()
            opt.zero_grad(set_to_none=True)
            loss.backward()
            opt.step()
            total += float(((error.detach() * scale) ** 2).sum())
        losses.append(total / len(rows))
        if checkpoint_dir is not None:
            trainer_module.save_checkpoint(
                Path(checkpoint_dir) / trainer_module.CHECKPOINT_NAME, device, module, opt, {"epochs_done": epoch + 1, "losses": losses}
            )
    net.feature_weights = weights.weight.detach().cpu().double().tolist()
    net.hidden_bias = hidden_bias.detach().cpu().double().tolist()
    net.output_weights = (out_weights.detach().cpu().double() * scale).tolist()
    net.output_bias = float(out_bias.detach().cpu().double()[0] * scale)
    return losses, device.describe()


# {
#   "責務": {"mean_squared_error": "FloatNet の予測と目標値の平均二乗誤差（cp^2）を返す（検証用）"},
#   "処理": ["各局面を predict して誤差の二乗を平均する"],
#   "引数": {"net": "FloatNet", "rows": "(特徴, 評価値) の組"},
#   "戻り値": {"mse": "平均二乗誤差。局面が空なら None"}
# }
def mean_squared_error(net: FloatNet, rows: list[tuple[list[int], int]]) -> float | None:
    if not rows:
        return None
    return sum((net.predict(features) - target) ** 2 for features, target in rows) / len(rows)


# {
#   "責務": {"run": "設定・教師データ・初期重みから学習し、整数の Network と記録を作る"},
#   "処理": ["設定を検査する", "--init があれば読み、なければ init_network で初期重みを作る", "教師を読み、末尾 valid_count 件を検証に分ける", "学習して量子化し、検証の量子化誤差を測る"],
#   "引数": {"args": "parse_args の結果"},
#   "戻り値": {"network": "量子化した Network", "record": "学習の記録（エポックの損失・件数・量子化誤差）"},
#   "エラー": {"TrainRunError": "入力の不備", "TrainConfigError": "設定の不備", "NnueError": "初期重みの不一致など"}
# }
def run(args: argparse.Namespace) -> tuple[Network, dict]:
    config = load_config(args.config)
    feature_count = config["feature_count"]
    if args.init is not None:
        start = load_network(args.init)
        if start.feature_count != feature_count or start.hidden_size != config["hidden_size"]:
            raise TrainRunError("--init の重みの形が設定と一致しません")
    else:
        start = init_network(config)
    mix = parse_mix(args.mix) if args.mix else None
    rows = load_rows(config["data"], feature_count, mix)
    if not (0 <= args.valid_count < len(rows)):
        raise TrainRunError("valid_count は 0 以上、局面数未満です")
    split = len(rows) - args.valid_count
    train_rows, valid_rows = rows[:split], rows[split:]
    net = float_from_network(start)
    optimizer = getattr(args, "optimizer", "sgd")
    if optimizer == "adam":
        losses, device_record = train_adam(
            net, train_rows, args.epochs, args.lr, config["init_seed"], getattr(args, "batch_size", 32),
            getattr(args, "device", None), getattr(args, "checkpoint_dir", None),
        )
    else:
        losses = train(net, train_rows, args.epochs, args.lr, config["init_seed"])
        device_record = {"name": "cpu", "note": "純 Python の SGD（参照実装）"}
    network = quantize_network(net)
    valid_features = [features for features, _ in valid_rows]
    record = {
        "teacher": config["teacher"],
        "mix": mix,
        "train_count": len(train_rows),
        "valid_count": len(valid_rows),
        "epochs": args.epochs,
        "lr": args.lr,
        "optimizer": optimizer,
        "device": device_record,
        "losses": losses,
        "valid_mse": mean_squared_error(net, valid_rows),
        "quantization": quantization_error(net, network, valid_features) if valid_features else None,
    }
    return network, record


# {
#   "責務": {"main": "学習の CLI を実行し、新規の出力先へ整数の重みと学習記録を書く"},
#   "処理": ["引数を読む", "run で学習する", "出力先が無ければ save_network で書く", "学習記録を標準出力へ JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、入力や設定の不備は 3"}
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="雪の村の死神ユキムラの NNUE 学習の実行")
    parser.add_argument("--config", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path, help="出力先（既存ファイルは上書きしません）")
    parser.add_argument("--init", type=Path, default=None, help="学習前の重み（kadoka.yuki_nnue.v1）。省略時は設定の seed から作る")
    parser.add_argument("--mix", default=None, help="教師混合（例: search_result=6,game_result=2）。教師データは targets を持つ")
    parser.add_argument("--epochs", required=True, type=int, help="エポック数（既定値は作らない）")
    parser.add_argument("--lr", required=True, type=float, help="学習率（既定値は作らない）")
    parser.add_argument("--optimizer", choices=("sgd", "adam"), default="sgd", help="最適化（adam は学習基盤 learning_core と torch を使い、GPU があれば GPU、無ければ CPU。sgd は依存の無い純 Python の参照実装）")
    parser.add_argument("--device", choices=("auto", "cpu", "gpu"), default=None, help="adam のデバイス（省略時は KADOKA_DEVICE、無ければ auto）")
    parser.add_argument("--checkpoint-dir", type=Path, default=None, help="adam のチェックポイントの保存先")
    parser.add_argument("--batch-size", type=int, default=32, help="adam のミニバッチの局面数")
    parser.add_argument("--valid-count", required=True, type=int, help="末尾から検証に分ける局面数（0 で分けない）")
    args = parser.parse_args(argv)
    try:
        if args.out.exists():
            raise TrainRunError(f"出力先が既に存在します（上書きしません）: {args.out}")
        network, record = run(args)
        save_network(network, args.out)
    except (TrainRunError, TrainConfigError, MixError, NnueError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return EXIT_INVALID
    print(json.dumps(record, ensure_ascii=False, indent=2))
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(main())
