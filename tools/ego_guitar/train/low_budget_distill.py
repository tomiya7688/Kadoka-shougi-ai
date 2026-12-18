#!/usr/bin/env python3
"""エゴギターマシーンの低予算向け事前確率の学習（CPU・numpy のみ）。

入力: kadoka_ego_guitar_real_bench emit が書いた TSV（1行 = 1局面の1合法手）。
目標: 256 シミュレーションの Gumbel 探索の訪問分布（search-aware な教師）。
モデル: 手ごとの特徴量の線形 softmax（温度1）。学習は目標とのクロスエントロピー。
出力: 重みファイル（version v1 / features 6 / weight 行 / fingerprint 行）と、版の情報の JSON。
GPU は使わない（この環境に GPU が無いため。GPU が使える環境では同じ入口を使う）。
"""

import argparse
import hashlib
import json
import sys

import numpy as np

FEATURE_NAMES = ["gain", "capture", "drop", "promote", "mate", "advance"]
VERSION = "v1"


def read_tsv(path):
    """
    責務: TSV を局面ごとの配列に読む。
    処理: [1: ヘッダを読み列名を確かめる] [2: 行を数値配列にする] [3: 局面の境界（開始位置）を作る]
    引数: path: TSV のパス
    戻り値: (split配列, 特徴量行列, 目標確率, 教師フラグ, 局面の開始位置)
    副作用: ファイルを読む
    エラー: 列が足りない・形式が違う時は ValueError
    """
    with open(path, encoding="utf-8") as handle:
        header = handle.readline().rstrip("\n").split("\t")
        expected = ["pos", "split", "move"] + FEATURE_NAMES + ["target", "teacher"]
        if header != expected:
            raise ValueError(f"unexpected header: {header}")
        splits, feats, targets, teachers, pos_ids = [], [], [], [], []
        for line in handle:
            cols = line.rstrip("\n").split("\t")
            if len(cols) != len(expected):
                raise ValueError("bad row")
            pos_ids.append(int(cols[0]))
            splits.append(cols[1])
            feats.append([float(v) for v in cols[3:9]])
            targets.append(float(cols[9]))
            teachers.append(int(cols[10]))
    pos_ids = np.asarray(pos_ids)
    starts = np.flatnonzero(np.r_[True, pos_ids[1:] != pos_ids[:-1]])
    return (
        np.asarray(splits),
        np.asarray(feats, dtype=np.float64),
        np.asarray(targets, dtype=np.float64),
        np.asarray(teachers, dtype=np.int64),
        starts,
    )


def group_softmax(logits, starts, counts):
    """
    責務: 局面（グループ）ごとの softmax を計算する。
    処理: [1: グループごとの最大値を引く] [2: 指数を取る] [3: グループごとの和で割る]
    引数: logits: 手ごとの点数, starts: 局面の開始位置, counts: 局面ごとの手数
    戻り値: 手ごとの確率（局面内で合計1）
    副作用: なし
    エラー: なし
    """
    top = np.maximum.reduceat(logits, starts)
    expo = np.exp(logits - np.repeat(top, counts))
    total = np.add.reduceat(expo, starts)
    return expo / np.repeat(total, counts)


def train(feats, targets, starts, counts, steps, lr, l2):
    """
    責務: 線形 softmax の重みを、目標確率とのクロスエントロピーで学習する（Adam）。
    処理: [1: 重みを0で始める] [2: 局面ごとの softmax の勾配を作る] [3: Adam で更新する] [4: 最後の損失を返す]
    引数: feats: 特徴量, targets: 目標確率, starts: 局面の開始位置, counts: 手数, steps: 更新回数, lr: 学習率, l2: 重み減衰
    戻り値: (重み, 損失の履歴)
    副作用: なし
    エラー: なし
    """
    weights = np.zeros(feats.shape[1])
    m = np.zeros_like(weights)
    v = np.zeros_like(weights)
    beta1, beta2, eps = 0.9, 0.999, 1e-8
    history = []
    groups = len(starts)
    for step in range(1, steps + 1):
        probs = group_softmax(feats @ weights, starts, counts)
        log_probs = np.log(np.maximum(probs, 1e-300))
        loss = -np.add.reduceat(targets * log_probs, starts).mean()
        grad = feats.T @ (probs - targets) / groups + l2 * weights
        m = beta1 * m + (1 - beta1) * grad
        v = beta2 * v + (1 - beta2) * grad * grad
        m_hat = m / (1 - beta1**step)
        v_hat = v / (1 - beta2**step)
        weights -= lr * m_hat / (np.sqrt(v_hat) + eps)
        history.append(float(loss))
    return weights, history


def evaluate(weights, feats, targets, teachers, starts, counts):
    """
    責務: 保留局面で、重みの予測の質（教師手との一致・KL）を測る。
    処理: [1: 局面ごとの softmax を作る] [2: 最大の手が教師手と一致した割合を数える] [3: 目標との KL の平均を出す]
    引数: weights: 重み, feats: 特徴量, targets: 目標確率, teachers: 教師フラグ, starts: 局面の開始位置, counts: 手数
    戻り値: {"top1_teacher": 一致率, "kl_to_target": 平均KL}
    副作用: なし
    エラー: なし
    """
    probs = group_softmax(feats @ weights, starts, counts)
    hits = 0
    for begin, count in zip(starts, counts):
        chosen = int(np.argmax(probs[begin : begin + count]))
        teacher = int(np.argmax(teachers[begin : begin + count]))
        hits += chosen == teacher
    safe_t = np.maximum(targets, 1e-300)
    kl_terms = targets * (np.log(safe_t) - np.log(np.maximum(probs, 1e-300)))
    kl = np.add.reduceat(kl_terms, starts).mean()
    return {"top1_teacher": hits / len(starts), "kl_to_target": float(kl)}


def write_weights(path, weights, fingerprint_source):
    """
    責務: 重みを版付きのテキストファイルに書く（Kadoka の C++ 側が読める形式）。
    処理: [1: version・features・weight 行を書く] [2: 内容の sha256 を fingerprint として末尾に書く],
    引数: path: 出力先, weights: 重み, fingerprint_source: 指紋の元にするテキスト
    戻り値: 指紋（sha256 の16進）
    副作用: ファイルへ書く
    エラー: 書けない時は OSError
    """
    body = [f"version {VERSION}", f"features {len(FEATURE_NAMES)}"]
    body += [f"weight {i} {value:.12g}" for i, value in enumerate(weights)]
    digest = hashlib.sha256(("\n".join(body) + "\n" + fingerprint_source).encode("utf-8")).hexdigest()
    with open(path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(body) + "\n")
        handle.write(f"fingerprint {digest}\n")
    return digest


def main(argv):
    """
    責務: 学習を実行し、重みファイルと版情報の JSON を書く。
    処理: [1: TSV を読む] [2: 訓練の局面で学習する] [3: 保留の局面で評価する] [4: 静的な駒得の重みと比べる] [5: 重みと JSON を書く],
    引数: argv: コマンドライン引数（--data, --out, --steps, --lr, --l2）
    戻り値: 終了コード（0）
    副作用: ファイルを書く・標準出力へ結果を書く
    エラー: 入力が不正なら ValueError
    """
    parser = argparse.ArgumentParser()
    parser.add_argument("--data", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--steps", type=int, default=600)
    parser.add_argument("--lr", type=float, default=0.05)
    parser.add_argument("--l2", type=float, default=1e-4)
    args = parser.parse_args(argv)

    splits, feats, targets, teachers, starts = read_tsv(args.data)
    counts = np.diff(np.r_[starts, len(feats)])
    train_pos = np.flatnonzero(splits[starts] == "train")
    hold_pos = np.flatnonzero(splits[starts] == "holdout")
    if len(train_pos) == 0 or len(hold_pos) == 0:
        raise ValueError("both train and holdout positions are required")

    def subset(positions):
        rows = np.concatenate([np.arange(starts[p], starts[p] + counts[p]) for p in positions])
        sub_counts = counts[positions]
        sub_starts = np.r_[0, np.cumsum(sub_counts)[:-1]]
        return rows, sub_counts, sub_starts

    tr_rows, tr_counts, tr_starts = subset(train_pos)
    ho_rows, ho_counts, ho_starts = subset(hold_pos)
    weights, history = train(
        feats[tr_rows], targets[tr_rows], tr_starts, tr_counts, args.steps, args.lr, args.l2
    )
    learned = evaluate(weights, feats[ho_rows], targets[ho_rows], teachers[ho_rows], ho_starts, ho_counts)
    static_weights = np.array([10.0, 0, 0, 0, 0, 0])
    static = evaluate(static_weights, feats[ho_rows], targets[ho_rows], teachers[ho_rows], ho_starts, ho_counts)

    with open(args.data, "rb") as handle:
        data_sha = hashlib.sha256(handle.read()).hexdigest()
    fingerprint = write_weights(args.out, weights, data_sha)
    info = {
        "id": "ego_guitar_prior",
        "version": VERSION,
        "features": FEATURE_NAMES,
        "weights": [float(w) for w in weights],
        "fingerprint": fingerprint,
        "data_sha256": data_sha,
        "train_positions": int(len(train_pos)),
        "holdout_positions": int(len(hold_pos)),
        "steps": args.steps,
        "lr": args.lr,
        "l2": args.l2,
        "loss_first": history[0],
        "loss_last": history[-1],
        "holdout_learned": learned,
        "holdout_static_material": static,
        "issue": "#312",
        "note": "CPU の学習。目標は探索訪問分布（256 sim の Gumbel 4回）。#498 の仮値を含む。",
    }
    with open(args.out + ".json", "w", encoding="utf-8") as handle:
        json.dump(info, handle, ensure_ascii=False, indent=2)
        handle.write("\n")
    print(json.dumps({k: info[k] for k in ["loss_first", "loss_last", "holdout_learned", "holdout_static_material"]}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
