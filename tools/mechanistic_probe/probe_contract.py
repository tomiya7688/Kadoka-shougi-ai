"""Mechanistic Probing の入出力契約と線形 probe の最小実装（Issue #289）。

内部表現（Raw/Integrated）の取り出しは依存先のため未実装です。このモジュールは、
取り出し済みの特徴量行列と概念ラベルを受け取り、線形 probe の復元度と
世代間の差分を返すだけです。結果を正しさの判定に使いません。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Dict, List, Optional, Sequence


# {
#   "責務": "1概念の線形 probe の学習結果と復元度（決定係数）を保持する",
#   "フィールド": {
#     "concept": "概念名（例: mobility）",
#     "generation_id": "世代の識別子（呼び出し側が与える文字列）",
#     "weights": "特徴量ごとの重み（長さ D）",
#     "bias": "切片",
#     "r2_train": "学習データ上の決定係数。分散が0なら None",
#     "r2_test": "評価データ上の決定係数。分散が0なら None",
#     "n_train": "学習データの件数",
#     "n_test": "評価データの件数"
#   },
#   "副作用": "なし",
#   "エラー": "生成は呼び出し側の fit_linear_probe が検査済みの値だけで行う",
#   "補足": "r2 は正しさの指標ではなく、表現から概念が線形に読めるかの診断値"
# }
@dataclass(frozen=True)
class ProbeResult:
    concept: str
    generation_id: str
    weights: List[float]
    bias: float
    r2_train: Optional[float]
    r2_test: Optional[float]
    n_train: int
    n_test: int


def _check_matrix(name: str, rows: Sequence[Sequence[float]]) -> int:
    # {
    #   "責務": "特徴量行列の形と値を検査する",
    #   "処理": "空・列数不一致・非有限値を拒否する",
    #   "引数": {"name": "エラー表示用の名前", "rows": "N×D の行列"},
    #   "戻り値": "列数 D",
    #   "エラー": "ValueError"
    # }
    if len(rows) == 0:
        raise ValueError(f"{name} が空です")
    width = len(rows[0])
    if width == 0:
        raise ValueError(f"{name} の特徴量の数が0です")
    for row in rows:
        if len(row) != width:
            raise ValueError(f"{name} の列数が一致しません")
        for value in row:
            if not math.isfinite(value):
                raise ValueError(f"{name} に有限でない値があります")
    return width


def _check_targets(name: str, values: Sequence[float], n: int) -> None:
    # {
    #   "責務": "目的変数の件数と値を検査する",
    #   "処理": "件数の一致と有限性を確認する",
    #   "引数": {"name": "エラー表示用の名前", "values": "目的変数", "n": "期待する件数"},
    #   "戻り値": "なし",
    #   "エラー": "ValueError"
    # }
    if len(values) != n:
        raise ValueError(f"{name} の件数が特徴量と一致しません")
    for value in values:
        if not math.isfinite(value):
            raise ValueError(f"{name} に有限でない値があります")


def _solve(matrix: List[List[float]], vector: List[float]) -> List[float]:
    # {
    #   "責務": "正方行列の連立一次方程式を部分ピボット付きガウス消去で解く",
    #   "処理": "前進消去と後退代入を行う。ピボットが極小なら特異とみなす",
    #   "引数": {"matrix": "n×n 行列", "vector": "長さ n の右辺"},
    #   "戻り値": "解の長さ n のリスト",
    #   "エラー": "特異な行列は ValueError"
    # }
    n = len(vector)
    a = [row[:] + [vector[i]] for i, row in enumerate(matrix)]
    for col in range(n):
        pivot = max(range(col, n), key=lambda r: abs(a[r][col]))
        if abs(a[pivot][col]) < 1e-12:
            raise ValueError("正規方程式が特異です。ridge を正の値にしてください")
        a[col], a[pivot] = a[pivot], a[col]
        for r in range(col + 1, n):
            factor = a[r][col] / a[col][col]
            for c in range(col, n + 1):
                a[r][c] -= factor * a[col][c]
    solution = [0.0] * n
    for r in range(n - 1, -1, -1):
        total = a[r][n] - sum(a[r][c] * solution[c] for c in range(r + 1, n))
        solution[r] = total / a[r][r]
    return solution


def _predict(weights: List[float], bias: float, row: Sequence[float]) -> float:
    # {
    #   "責務": "1行の線形予測値を計算する",
    #   "処理": "bias + 重み・特徴量 を固定順で合計する",
    #   "引数": {"weights": "重み", "bias": "切片", "row": "1件の特徴量"},
    #   "戻り値": "予測値",
    #   "エラー": "なし"
    # }
    total = bias
    for w, x in zip(weights, row):
        total += w * x
    return total


def _r2(targets: Sequence[float], predictions: Sequence[float]) -> Optional[float]:
    # {
    #   "責務": "決定係数 R² を計算する",
    #   "処理": "1 - 残差平方和 / 総平方和。総平方和が0なら None を返す",
    #   "引数": {"targets": "実測値", "predictions": "予測値"},
    #   "戻り値": "R² または None（未定義）",
    #   "エラー": "なし"
    # }
    mean = sum(targets) / len(targets)
    ss_tot = sum((t - mean) ** 2 for t in targets)
    if ss_tot == 0.0:
        return None
    ss_res = sum((t - p) ** 2 for t, p in zip(targets, predictions))
    return 1.0 - ss_res / ss_tot


def fit_linear_probe(
    concept: str,
    generation_id: str,
    features_train: Sequence[Sequence[float]],
    targets_train: Sequence[float],
    features_test: Sequence[Sequence[float]],
    targets_test: Sequence[float],
    ridge: float,
) -> ProbeResult:
    # {
    #   "責務": "学習データで線形 probe を当てはめ、学習・評価データの R² を返す",
    #   "処理": "切片を罰則なしで含む正規方程式を解く。ridge は切片以外の重みに掛ける",
    #   "引数": {
    #     "concept": "概念名",
    #     "generation_id": "世代の識別子",
    #     "features_train": "学習用の N×D 特徴量",
    #     "targets_train": "学習用の概念ラベル（長さ N）",
    #     "features_test": "評価用の M×D 特徴量（D は学習と一致）",
    #     "targets_test": "評価用の概念ラベル（長さ M）",
    #     "ridge": "0以上の罰則係数。既定値は置かない（呼び出し側が明示する）"
    #   },
    #   "戻り値": "ProbeResult",
    #   "副作用": "なし",
    #   "エラー": "形・値の不正、ridge が負または非有限、特異な正規方程式は ValueError"
    # }
    if not math.isfinite(ridge) or ridge < 0.0:
        raise ValueError("ridge は0以上の有限値である必要があります")
    width = _check_matrix("features_train", features_train)
    _check_targets("targets_train", targets_train, len(features_train))
    test_width = _check_matrix("features_test", features_test)
    if test_width != width:
        raise ValueError("features_test の特徴量の数が学習データと一致しません")
    _check_targets("targets_test", targets_test, len(features_test))

    dim = width + 1  # 先頭に切片の列を置く
    xtx = [[0.0] * dim for _ in range(dim)]
    xty = [0.0] * dim
    for row, y in zip(features_train, targets_train):
        augmented = [1.0] + list(row)
        for i in range(dim):
            xty[i] += augmented[i] * y
            for j in range(dim):
                xtx[i][j] += augmented[i] * augmented[j]
    for i in range(1, dim):
        xtx[i][i] += ridge  # 切片（添字0）には罰則を掛けない
    solution = _solve(xtx, xty)
    bias = solution[0]
    weights = solution[1:]

    preds_train = [_predict(weights, bias, row) for row in features_train]
    preds_test = [_predict(weights, bias, row) for row in features_test]
    return ProbeResult(
        concept=concept,
        generation_id=generation_id,
        weights=weights,
        bias=bias,
        r2_train=_r2(targets_train, preds_train),
        r2_test=_r2(targets_test, preds_test),
        n_train=len(features_train),
        n_test=len(features_test),
    )


def compare_generations(
    older: Sequence[ProbeResult], newer: Sequence[ProbeResult]
) -> Dict[str, Optional[float]]:
    # {
    #   "責務": "同じ概念の2世代の評価データ上の R² の差を返す（診断用）",
    #   "処理": "概念名で対応付け、newer.r2_test - older.r2_test を計算する。片方が None なら差も None",
    #   "引数": {"older": "古い世代の結果", "newer": "新しい世代の結果"},
    #   "戻り値": "概念名から差分（新 - 旧）への辞書。対応しない概念は含めない",
    #   "副作用": "なし",
    #   "エラー": "同じ概念が重複する場合は ValueError",
    #   "補足": "差の正負を良し悪しの判定として扱わない。negative transfer の確認に使う"
    # }
    old_map: Dict[str, ProbeResult] = {}
    for result in older:
        if result.concept in old_map:
            raise ValueError(f"旧世代に概念 {result.concept} が重複しています")
        old_map[result.concept] = result
    new_map: Dict[str, ProbeResult] = {}
    for result in newer:
        if result.concept in new_map:
            raise ValueError(f"新世代に概念 {result.concept} が重複しています")
        new_map[result.concept] = result
    diff: Dict[str, Optional[float]] = {}
    for concept, new_result in new_map.items():
        old_result = old_map.get(concept)
        if old_result is None:
            continue
        if new_result.r2_test is None or old_result.r2_test is None:
            diff[concept] = None
        else:
            diff[concept] = new_result.r2_test - old_result.r2_test
    return diff
