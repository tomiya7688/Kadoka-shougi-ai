#!/usr/bin/env python3
"""Mechanistic Probing / Representation Diagnostics v1（標準ライブラリのみ）。

内部表現 X（行 = 局面、列 = 次元）から、概念 y（mobility・risk・king safety・holes 等）が
線形（リッジ）回帰で復元できるかを保留データで測る。世代比較・negative transfer・
feature collapse の診断を返す。

使い方:
  from mechanistic_probe import evaluate_probe, probe_report, generation_delta
  report = probe_report(X, {"mobility": y_mob}, n_test=20, alpha=1.0, seed=1)

結果の値は診断用であり、正しさ（局面の評価の正否）の判定に使わない。
すべての報告は "used_for_correctness": False を持つ。
不正な入力は ValueError を送出する。
"""

from __future__ import annotations

import math
from typing import Any

# 仮の値 #289（学習済み表現で調整する。現時点では合成データでの試験のみ）
DEFAULT_ALPHA = 1.0
DEFAULT_NEGATIVE_TRANSFER_TOLERANCE = 0.05
DEFAULT_COLLAPSE_VARIANCE_EPS = 1e-12
DEFAULT_COLLAPSE_DEAD_RATIO = 0.5
DEFAULT_COLLAPSE_REDUNDANCY = 0.95
SINGULAR_EPS = 1e-12
LCG_A = 1664525
LCG_C = 1013904223
LCG_M = 2**32


# {
#   "責務": "行列 X の形（非空・各行の長さが同じ・有限の実数）を検査し、行数と列数を返す",
#   "処理": ["X が空でないことを確かめる", "各行の長さが同じであることを確かめる",
#           "bool を除く有限の実数であることを確かめる"],
#   "引数": {"X": "行の list の list（特徴行列）"},
#   "戻り値": "(行数, 列数) のタプル",
#   "エラー": "形式が不正な場合 ValueError",
#   "補足": ["副作用なし"]
# }
def _check_matrix(X: Any) -> tuple[int, int]:
    if not isinstance(X, list) or not X:
        raise ValueError("X は空でない list でなければなりません")
    width = None
    for i, row in enumerate(X):
        if not isinstance(row, list):
            raise ValueError(f"X[{i}] は list でなければなりません")
        if width is None:
            width = len(row)
        if len(row) != width or width == 0:
            raise ValueError(f"X[{i}] の長さが他の行と一致しないか 0 です")
        for j, value in enumerate(row):
            _check_number(value, f"X[{i}][{j}]")
    return len(X), width


# {
#   "責務": "1 個の値が bool でない有限の実数であることを確かめる",
#   "処理": ["bool を拒否する", "int か float であることを確かめる", "nan と inf を拒否する"],
#   "引数": {"value": "検査する値", "where": "エラー文に出す位置"},
#   "戻り値": "なし（不正なら例外）",
#   "エラー": "不正な値は ValueError",
#   "補足": ["副作用なし"]
# }
def _check_number(value: Any, where: str) -> None:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{where} は実数でなければなりません")
    if not math.isfinite(value):
        raise ValueError(f"{where} は有限の値でなければなりません")


# {
#   "責務": "目標の list が行数と一致し、各要素が有限の実数であることを確かめる",
#   "処理": ["長さが n と一致するか確かめる", "各要素を _check_number で検査する"],
#   "引数": {"y": "目標値の list", "n": "期待する長さ", "name": "エラー文に出す名前"},
#   "戻り値": "float に変換した list",
#   "エラー": "長さや値が不正なら ValueError",
#   "補足": ["副作用なし"]
# }
def _check_target(y: Any, n: int, name: str) -> list[float]:
    if not isinstance(y, list) or len(y) != n:
        raise ValueError(f"{name} は長さ {n} の list でなければなりません")
    for i, value in enumerate(y):
        _check_number(value, f"{name}[{i}]")
    return [float(v) for v in y]


# {
#   "責務": "正規方程式の線形連立方程式 A w = b を部分選択付きガウス消去法で解く",
#   "処理": ["列ごとに絶対値最大の行を軸に選ぶ", "前進消去で下三角を 0 にする", "後退代入で解を求める"],
#   "引数": {"A": "p x p の係数行列（list の list）", "b": "長さ p の右辺"},
#   "戻り値": "解 w（長さ p の list）",
#   "エラー": "軸がほぼ 0 の特異な場合 ValueError",
#   "補足": ["A と b は書き換えない（コピーして作業する）"]
# }
def _solve(A: list[list[float]], b: list[float]) -> list[float]:
    p = len(b)
    M = [A[i][:] + [b[i]] for i in range(p)]
    for col in range(p):
        pivot = max(range(col, p), key=lambda r: abs(M[r][col]))
        if abs(M[pivot][col]) < SINGULAR_EPS:
            raise ValueError("正規方程式が特異です（alpha を大きくしてください）")
        M[col], M[pivot] = M[pivot], M[col]
        for r in range(col + 1, p):
            factor = M[r][col] / M[col][col]
            if factor != 0.0:
                for c in range(col, p + 1):
                    M[r][c] -= factor * M[col][c]
    w = [0.0] * p
    for r in range(p - 1, -1, -1):
        acc = M[r][p] - sum(M[r][c] * w[c] for c in range(r + 1, p))
        w[r] = acc / M[r][r]
    return w


# {
#   "責務": "特徴行列と目標から、中心化したリッジ回帰（線形プローブ）を学習する",
#   "処理": ["X と y の平均を引いて中心化する", "(Xc^T Xc + alpha I) w = Xc^T yc を解く",
#           "切片 = 目標の平均 - w と特徴平均の内積 を求める"],
#   "引数": {"X": "特徴行列（行 = 局面）", "y": "目標の list", "alpha": "正則化の強さ（0 より大きい実数）"},
#   "戻り値": "{weights: 重み list, bias: 切片, x_mean: 特徴の平均 list}",
#   "エラー": "形式が不正、alpha が 0 以下、特異な場合 ValueError",
#   "補足": ["alpha > 0 なので、特徴が相関していても解ける", "副作用なし"]
# }
def fit_ridge(X: list[list[float]], y: list[float], alpha: float = DEFAULT_ALPHA) -> dict[str, Any]:
    n, p = _check_matrix(X)
    yv = _check_target(y, n, "y")
    _check_number(alpha, "alpha")
    if alpha <= 0:
        raise ValueError("alpha は 0 より大きくなければなりません")
    x_mean = [sum(X[i][j] for i in range(n)) / n for j in range(p)]
    y_mean = sum(yv) / n
    Xc = [[X[i][j] - x_mean[j] for j in range(p)] for i in range(n)]
    yc = [v - y_mean for v in yv]
    A = [[sum(Xc[i][j] * Xc[i][k] for i in range(n)) + (alpha if j == k else 0.0) for k in range(p)] for j in range(p)]
    b = [sum(Xc[i][j] * yc[i] for i in range(n)) for j in range(p)]
    weights = _solve(A, b)
    bias = y_mean - sum(weights[j] * x_mean[j] for j in range(p))
    return {"weights": weights, "bias": bias, "x_mean": x_mean}


# {
#   "責務": "学習済みの線形プローブで特徴行列の予測値を返す",
#   "処理": ["各行の重みとの内積に切片を足す"],
#   "引数": {"model": "fit_ridge の戻り値", "X": "特徴行列（列数は重みと一致すること）"},
#   "戻り値": "予測値の list",
#   "エラー": "列数が一致しなければ ValueError",
#   "補足": ["副作用なし"]
# }
def predict(model: dict[str, Any], X: list[list[float]]) -> list[float]:
    n, p = _check_matrix(X)
    if p != len(model["weights"]):
        raise ValueError("X の列数が学習時の次元と一致しません")
    w = model["weights"]
    return [sum(X[i][j] * w[j] for j in range(p)) + model["bias"] for i in range(n)]


# {
#   "責務": "決定的な置換（線形合同法と Fisher–Yates）で 0 から n-1 の並べ替えを作る",
#   "処理": ["状態を seed から作る", "後ろから順に LCG で添字を選び交換する"],
#   "引数": {"n": "要素数（1 以上）", "seed": "非負の整数"},
#   "戻り値": "0 から n-1 の順列 list",
#   "エラー": "n が 1 未満、seed が非負の整数でない場合 ValueError",
#   "補足": ["標準ライブラリの乱数の版差を避けるため自前で作る"]
# }
def seeded_permutation(n: int, seed: int) -> list[int]:
    if isinstance(n, bool) or not isinstance(n, int) or n < 1:
        raise ValueError("n は 1 以上の整数でなければなりません")
    if isinstance(seed, bool) or not isinstance(seed, int) or seed < 0:
        raise ValueError("seed は非負の整数でなければなりません")
    perm = list(range(n))
    state = seed % LCG_M
    for i in range(n - 1, 0, -1):
        state = (LCG_A * state + LCG_C) % LCG_M
        j = state % (i + 1)
        perm[i], perm[j] = perm[j], perm[i]
    return perm


# {
#   "責務": "予測と正解から決定係数（R^2）を求める",
#   "処理": ["残差平方和と全平方和を計算する", "1 - 残差平方和 / 全平方和 を返す"],
#   "引数": {"y_true": "正解の list", "y_pred": "予測の list（同じ長さ）"},
#   "戻り値": "R^2（float）。正解が全て同じで全平方和が 0 のときは None",
#   "エラー": "長さが違う場合 ValueError",
#   "補足": ["None は「定義できない」を表し、0 とは区別する"]
# }
def r2_score(y_true: list[float], y_pred: list[float]) -> float | None:
    if len(y_true) != len(y_pred) or not y_true:
        raise ValueError("y_true と y_pred は同じ長さの空でない list でなければなりません")
    mean = sum(y_true) / len(y_true)
    ss_tot = sum((v - mean) ** 2 for v in y_true)
    ss_res = sum((t - p) ** 2 for t, p in zip(y_true, y_pred))
    if ss_tot == 0.0:
        return None
    return 1.0 - ss_res / ss_tot


# {
#   "責務": "予測と正解から平均二乗誤差（MSE）を求める",
#   "処理": ["差の二乗の平均を計算する"],
#   "引数": {"y_true": "正解の list", "y_pred": "予測の list（同じ長さ）"},
#   "戻り値": "MSE（float）",
#   "エラー": "長さが違う、または空の場合 ValueError",
#   "補足": ["副作用なし"]
# }
def mse(y_true: list[float], y_pred: list[float]) -> float:
    if len(y_true) != len(y_pred) or not y_true:
        raise ValueError("y_true と y_pred は同じ長さの空でない list でなければなりません")
    return sum((t - p) ** 2 for t, p in zip(y_true, y_pred)) / len(y_true)


# {
#   "責務": "1 つの概念について、決定的な分割で学習と保留評価を行い、プローブの結果を返す",
#   "処理": ["seed から並べ替えを作り、末尾 n_test 件を保留にする", "残りで fit_ridge を学習する",
#           "保留データで R^2 と MSE を求める"],
#   "引数": {"X": "特徴行列", "y": "概念の目標 list", "concept": "概念名",
#           "n_test": "保留件数（1 以上、かつ n - 2 以下）", "alpha": "正則化の強さ", "seed": "分割の種"},
#   "戻り値": "{concept, n_train, n_test, r2, mse, used_for_correctness: False}",
#   "エラー": "形式が不正、n_test が範囲外の場合 ValueError",
#   "補足": ["結果は診断用で、正しさの判定に使わない"]
# }
def evaluate_probe(X: list[list[float]], y: list[float], concept: str, n_test: int,
                   alpha: float = DEFAULT_ALPHA, seed: int = 0) -> dict[str, Any]:
    n, _ = _check_matrix(X)
    yv = _check_target(y, n, "y")
    if isinstance(n_test, bool) or not isinstance(n_test, int) or n_test < 1 or n - n_test < 2:
        raise ValueError("n_test は 1 以上で、学習件数が 2 以上になる値でなければなりません")
    order = seeded_permutation(n, seed)
    train_idx, test_idx = order[: n - n_test], order[n - n_test:]
    model = fit_ridge([X[i] for i in train_idx], [yv[i] for i in train_idx], alpha)
    y_test = [yv[i] for i in test_idx]
    y_pred = predict(model, [X[i] for i in test_idx])
    return {
        "concept": concept,
        "n_train": len(train_idx),
        "n_test": len(test_idx),
        "r2": r2_score(y_test, y_pred),
        "mse": mse(y_test, y_pred),
        "used_for_correctness": False,
    }


# {
#   "責務": "複数の概念について線形プローブを行い、概念名順の報告にまとめる",
#   "処理": ["概念名を昇順に並べる", "概念ごとに evaluate_probe を呼ぶ", "報告の共通フラグを付ける"],
#   "引数": {"X": "特徴行列", "targets": "概念名から目標 list への dict", "n_test": "保留件数",
#           "alpha": "正則化の強さ", "seed": "分割の種"},
#   "戻り値": "{probes: {概念名: 結果}, used_for_correctness: False}",
#   "エラー": "targets が空、または個別の検査で不正な場合 ValueError",
#   "補足": ["同じ入力と種なら結果は一致する"]
# }
def probe_report(X: list[list[float]], targets: dict[str, list[float]], n_test: int,
                 alpha: float = DEFAULT_ALPHA, seed: int = 0) -> dict[str, Any]:
    if not isinstance(targets, dict) or not targets:
        raise ValueError("targets は空でない dict でなければなりません")
    probes = {
        name: evaluate_probe(X, targets[name], name, n_test, alpha, seed)
        for name in sorted(targets)
    }
    return {"probes": probes, "used_for_correctness": False}


# {
#   "責務": "2 つの世代の報告を比べ、概念ごとの R^2 の変化量を返す",
#   "処理": ["概念名の集合が一致するか確かめる", "概念ごとに new - old を計算する", "どちらかが None なら変化量も None にする"],
#   "引数": {"old_report": "前の世代の probe_report", "new_report": "後の世代の probe_report"},
#   "戻り値": "{概念名: {old_r2, new_r2, delta}} の dict",
#   "エラー": "概念名の集合が一致しない場合 ValueError",
#   "補足": ["変化量は解釈の良し悪しではなく、表現の変化を見るための値"]
# }
def generation_delta(old_report: dict[str, Any], new_report: dict[str, Any]) -> dict[str, dict[str, Any]]:
    old, new = old_report["probes"], new_report["probes"]
    if set(old) != set(new):
        raise ValueError("2 つの報告の概念名が一致しません")
    result: dict[str, dict[str, Any]] = {}
    for name in sorted(old):
        a, b = old[name]["r2"], new[name]["r2"]
        delta = None if a is None or b is None else b - a
        result[name] = {"old_r2": a, "new_r2": b, "delta": delta}
    return result


# {
#   "責務": "後の世代で R^2 が大きく下がった概念（negative transfer の候補）を返す",
#   "処理": ["両方の報告にある概念を昇順に調べる", "前の R^2 - 後の R^2 が tolerance を超えるものを選ぶ",
#           "どちらかが None の概念は除く"],
#   "引数": {"before_report": "前の世代の probe_report", "after_report": "後の世代の probe_report",
#           "tolerance": "下がり幅の許容値（0 以上）"},
#   "戻り値": "[{concept, drop}] の list（概念名順）",
#   "エラー": "tolerance が負の場合 ValueError",
#   "補足": ["既定の許容値は仮の値 #289", "候補の検出であり、原因の断定ではない"]
# }
def negative_transfer(before_report: dict[str, Any], after_report: dict[str, Any],
                      tolerance: float = DEFAULT_NEGATIVE_TRANSFER_TOLERANCE) -> list[dict[str, Any]]:
    _check_number(tolerance, "tolerance")
    if tolerance < 0:
        raise ValueError("tolerance は 0 以上でなければなりません")
    before, after = before_report["probes"], after_report["probes"]
    flagged = []
    for name in sorted(set(before) & set(after)):
        a, b = before[name]["r2"], after[name]["r2"]
        if a is None or b is None:
            continue
        drop = a - b
        if drop > tolerance:
            flagged.append({"concept": name, "drop": drop})
    return flagged


# {
#   "責務": "特徴行列の次元が潰れていないか（死んだ次元と冗長な次元）を測る",
#   "処理": ["各次元の分散が variance_eps 以下なら死んだ次元とする", "生きた次元の対の相関の絶対値の平均を求める",
#           "死んだ次元の割合か冗長さが閾値以上なら collapsed とする"],
#   "引数": {"X": "特徴行列", "variance_eps": "死んだ次元とみなす分散の上限", "dead_ratio": "死んだ次元の割合の閾値",
#           "redundancy": "生きた次元の平均絶対相関の閾値"},
#   "戻り値": "{n_dims, dead_dims, dead_ratio, redundancy（2 次元未満なら None）, collapsed}",
#   "エラー": "形式が不正、または閾値が範囲外の場合 ValueError",
#   "補足": ["閾値は仮の値 #289", "副作用なし"]
# }
def feature_collapse(X: list[list[float]], variance_eps: float = DEFAULT_COLLAPSE_VARIANCE_EPS,
                     dead_ratio: float = DEFAULT_COLLAPSE_DEAD_RATIO,
                     redundancy: float = DEFAULT_COLLAPSE_REDUNDANCY) -> dict[str, Any]:
    n, p = _check_matrix(X)
    for name, value in (("variance_eps", variance_eps), ("dead_ratio", dead_ratio), ("redundancy", redundancy)):
        _check_number(value, name)
    if variance_eps < 0 or not (0.0 <= dead_ratio <= 1.0) or not (0.0 <= redundancy <= 1.0):
        raise ValueError("閾値が範囲外です")
    means = [sum(X[i][j] for i in range(n)) / n for j in range(p)]
    cols = [[X[i][j] - means[j] for i in range(n)] for j in range(p)]
    norms = [sum(v * v for v in col) / n for col in cols]
    live = [j for j in range(p) if norms[j] > variance_eps]
    dead = p - len(live)
    ratio = dead / p
    redund = None
    if len(live) >= 2:
        pairs = []
        for a in range(len(live)):
            for b in range(a + 1, len(live)):
                ca, cb = cols[live[a]], cols[live[b]]
                denom = math.sqrt(sum(v * v for v in ca) * sum(v * v for v in cb))
                pairs.append(abs(sum(x * y for x, y in zip(ca, cb))) / denom if denom > 0 else 0.0)
        redund = sum(pairs) / len(pairs)
    collapsed = ratio >= dead_ratio or (redund is not None and redund >= redundancy)
    return {"n_dims": p, "dead_dims": dead, "dead_ratio": ratio, "redundancy": redund, "collapsed": collapsed}
