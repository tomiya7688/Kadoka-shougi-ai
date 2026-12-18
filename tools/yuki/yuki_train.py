#!/usr/bin/env python3
"""雪の村の死神ユキムラの NNUE 学習の実行本体（Issue #305 完了条件「学習可能なNNUE系モデル」）。

浮動小数の確率的勾配降下で学習し、保存の直前に整数へ量子化する（doc/ai/yuki/YUKIMURA_NNUE_V1.md §3）。
学習前の重みは --init で既存の kadoka.yuki_nnue.v1 を指定できる（矛盾 06 の決定: 直前の採用版を基準にする）。
"""

from __future__ import annotations

import argparse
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


# {
#   "責務": {"train_adam": "浮動小数の NNUE をミニバッチの Adam で学習する（numpy。大きい特徴数でも実用的な速さで収束させる）"},
#   "処理": ["特徴の重み・隠れ層バイアス・出力重み・出力バイアスを配列にする", "seed から決まる順序でミニバッチに分ける", "出力を ADAM_TARGET_SCALE で割った単位で誤差を求める", "Adam で更新して FloatNet へ書き戻す"],
#   "引数": {"net": "更新する FloatNet（副作用で書き換える）", "rows": "学習する (特徴, 評価値) の組", "epochs": "エポック数（1 以上）", "lr": "学習率（正の有限数）", "seed": "並べ替えの乱数種", "batch_size": "ミニバッチの局面数（1 以上）"},
#   "戻り値": {"losses": "エポックごとの平均二乗誤差（cp^2）"},
#   "副作用": "net の重みとバイアスを書き換える",
#   "エラー": {"TrainRunError": "エポック数・学習率・バッチの大きさが不正、または局面が空のとき"}
# }
def train_adam(net: FloatNet, rows: list[tuple[list[int], int]], epochs: int, lr: float, seed: int, batch_size: int) -> list[float]:
    import numpy as np

    if epochs < 1 or batch_size < 1:
        raise TrainRunError("epochs と batch_size は 1 以上です")
    if not (lr > 0 and lr != float("inf")):
        raise TrainRunError("lr は正の有限数です")
    if not rows:
        raise TrainRunError("学習する局面がありません")
    scale = ADAM_TARGET_SCALE
    params = {
        "w": np.array(net.feature_weights, dtype=np.float64),
        "hb": np.array(net.hidden_bias, dtype=np.float64),
        "ow": np.array(net.output_weights, dtype=np.float64) / scale,
        "ob": np.array([net.output_bias], dtype=np.float64) / scale,
    }
    moments = {key: (np.zeros_like(value), np.zeros_like(value)) for key, value in params.items()}
    rng = random.Random(seed)
    order = list(range(len(rows)))
    losses: list[float] = []
    step = 0
    for _ in range(epochs):
        rng.shuffle(order)
        total = 0.0
        for begin in range(0, len(order), batch_size):
            batch = [rows[i] for i in order[begin : begin + batch_size]]
            counts = np.array([len(f) for f, _ in batch])
            index = np.concatenate([np.array(f, dtype=np.int64) for f, _ in batch]) if counts.sum() else np.zeros(0, dtype=np.int64)
            starts = np.concatenate(([0], np.cumsum(counts)[:-1]))
            summed = np.add.reduceat(params["w"][index], starts, axis=0) if index.size else np.zeros((len(batch), params["hb"].size))
            summed[counts == 0] = 0.0
            pre = summed + params["hb"]
            hidden = np.clip(pre, 0.0, 1.0)
            prediction = hidden @ params["ow"] + params["ob"][0]
            target = np.array([t for _, t in batch], dtype=np.float64) / scale
            error = prediction - target
            total += float(np.sum((error * scale) ** 2))
            d_out = 2.0 * error / len(batch)
            grads = {
                "ow": hidden.T @ d_out,
                "ob": np.array([d_out.sum()]),
            }
            d_pre = np.outer(d_out, params["ow"]) * ((pre > 0.0) & (pre < 1.0))
            grads["hb"] = d_pre.sum(axis=0)
            grad_w = np.zeros_like(params["w"])
            if index.size:
                np.add.at(grad_w, index, np.repeat(d_pre, counts, axis=0))
            grads["w"] = grad_w
            step += 1
            for key, grad in grads.items():
                m, v = moments[key]
                m *= 0.9
                m += 0.1 * grad
                v *= 0.999
                v += 0.001 * grad * grad
                m_hat = m / (1.0 - 0.9**step)
                v_hat = v / (1.0 - 0.999**step)
                params[key] -= lr * m_hat / (np.sqrt(v_hat) + 1e-8)
        losses.append(total / len(rows))
    net.feature_weights = params["w"].tolist()
    net.hidden_bias = params["hb"].tolist()
    net.output_weights = (params["ow"] * scale).tolist()
    net.output_bias = float(params["ob"][0] * scale)
    return losses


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
        losses = train_adam(net, train_rows, args.epochs, args.lr, config["init_seed"], getattr(args, "batch_size", 32))
    else:
        losses = train(net, train_rows, args.epochs, args.lr, config["init_seed"])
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
    parser.add_argument("--optimizer", choices=("sgd", "adam"), default="sgd", help="最適化（adam は numpy が必要。大きい特徴集合ではこちらを使う）")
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
