"""学習の更新式と、学習率・許容量のデータからの推定（Issue #428）。

損失 L(θ) を最小化する勾配法の1ステップを扱う。学習率は固定値を置かず、
データ（前回の勾配との差・損失の減り方）から推定する。許容量は同一条件の
繰り返し測定の雑音から推定する。学習本体（モデルの forward/backward）は含まない。
"""

from __future__ import annotations

import math
from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

# Armijo 条件の係数。Nocedal & Wright「Numerical Optimization」の標準値 1e-4。
# 学習の結果から調整した値ではない（理論上の十分減少の条件）。
ARMIJO_C = 1e-4
# 後退探索で学習率を縮める倍率。標準の 0.5（半分ずつ縮める）。
SHRINK = 0.5
# 後退探索の回数の上限。0.5^60 ≈ 1e-18 で、倍精度の丸めより小さい歩幅に達するため打ち切る。
MAX_HALVINGS = 60
# 雑音の許容量の係数 k（許容量 = k × 標準偏差）。k = 2 は正規分布の約 95%（両側 1.96 に近い）。
# 統計の慣習で、学習の結果に合わせた値ではない。
NOISE_K = 2.0


def _dot(a: Sequence[float], b: Sequence[float]) -> float:
    return sum(x * y for x, y in zip(a, b))


def _norm(a: Sequence[float]) -> float:
    return math.sqrt(_dot(a, a))


def _check_same_length(a: Sequence[float], b: Sequence[float]) -> None:
    if len(a) != len(b) or len(a) == 0:
        raise ValueError("ベクトルの長さが一致し、1 以上である必要があります")


# {
#   "責務": {"update_parameters": "勾配法の1ステップ（θ ← θ − lr × 勾配）を行う"},
#   "処理": ["θ と勾配の長さが一致するか検査する", "lr が有限かつ正か検査する", "各成分を θ − lr × 勾配 にする"],
#   "引数": {"theta": "現在のパラメータ", "grad": "損失の勾配（θ と同じ長さ）", "lr": "学習率（正の有限な数）"},
#   "戻り値": {"theta_new": "更新後のパラメータ（新しいリスト。引数は変えない）"},
#   "エラー": {"ValueError": "長さが合わない、または lr が正の有限数でないとき"}
# }
def update_parameters(theta: Sequence[float], grad: Sequence[float], lr: float) -> List[float]:
    _check_same_length(theta, grad)
    if not math.isfinite(lr) or lr <= 0:
        raise ValueError(f"学習率は正の有限な数である必要があります: {lr!r}")
    return [t - lr * g for t, g in zip(theta, grad)]


# {
#   "責務": {"initial_step": "前回の情報がない最初のステップの学習率を、勾配の大きさから推定する"},
#   "処理": ["勾配のノルムを求める", "0 なら推定できないため ValueError にする", "1 / ノルム を返す（最初の更新で移動量が長さ 1 になる）"],
#   "引数": {"grad": "現在の勾配"},
#   "戻り値": {"lr": "初期の学習率（正の有限な数）"},
#   "エラー": {"ValueError": "勾配が零ベクトル、または非有限のとき"}
# }
def initial_step(grad: Sequence[float]) -> float:
    norm = _norm(grad)
    if not math.isfinite(norm) or norm == 0:
        raise ValueError("勾配が零または非有限のため、初期の学習率を推定できません")
    return 1.0 / norm


# {
#   "責務": {"bb_step": "前回との差（Barzilai-Borwein 式）から学習率を推定する"},
#   "処理": ["s = θ_k − θ_{k−1}、y = 勾配_k − 勾配_{k−1} を受け取る", "s·y が正か検査する", "学習率 = (s·s) / (s·y) を返す"],
#   "引数": {"s": "パラメータの変化量", "y": "勾配の変化量（s と同じ長さ）"},
#   "戻り値": {"lr": "推定された学習率（正の有限な数）"},
#   "エラー": {"ValueError": "長さが合わない、s·y が正でない、または結果が有限でないとき"},
#   "補足": ["曲率が正のとき、学習率は 1 / 曲率 の推定になる（Barzilai & Borwein 1988）"]
# }
def bb_step(s: Sequence[float], y: Sequence[float]) -> float:
    _check_same_length(s, y)
    sy = _dot(s, y)
    if not math.isfinite(sy) or sy <= 0:
        raise ValueError("s·y が正でないため、Barzilai-Borwein の学習率を推定できません")
    lr = _dot(s, s) / sy
    if not math.isfinite(lr) or lr <= 0:
        raise ValueError("推定した学習率が正の有限な数ではありません")
    return lr


# {
#   "責務": {"armijo_step": "損失が十分に減るまで学習率を後退探索で縮め、更新を決める"},
#   "処理": [
#     "初期の学習率 lr_init から始める",
#     "新しい θ で損失を測り、L(新) < L(旧) かつ L(新) ≤ L(旧) − c × lr × |勾配|² を満たすか調べる（丸めによる見かけの一致を除く）",
#     "満たさなければ学習率を SHRINK 倍して再試行する（MAX_HALVINGS 回まで）",
#     "満たしたら更新後の θ と学習率を返す。満たさなければ θ を変えず採用しないと返す"
#   ],
#   "引数": {
#     "theta": "現在のパラメータ",
#     "grad": "現在の勾配",
#     "loss": "損失関数（パラメータのリストを受け取り、実数を返す）",
#     "lr_init": "初期の学習率（正の有限な数）"
#   },
#   "戻り値": {
#     "result": "accepted（採用されたか）、theta（採用時は更新後、不採用時は元の値）、lr（最後に試した学習率）、halvings（縮めた回数）を持つ辞書"
#   },
#   "副作用": {"関数呼び出し": "loss を複数回呼ぶ"},
#   "エラー": {"ValueError": "長さが合わない、lr_init が正の有限数でないとき"}
# }
def armijo_step(
    theta: Sequence[float],
    grad: Sequence[float],
    loss: Callable[[List[float]], float],
    lr_init: float,
) -> Dict[str, Any]:
    _check_same_length(theta, grad)
    if not math.isfinite(lr_init) or lr_init <= 0:
        raise ValueError(f"初期の学習率は正の有限な数である必要があります: {lr_init!r}")
    base = loss(list(theta))
    gg = _dot(grad, grad)
    lr = lr_init
    for halvings in range(MAX_HALVINGS + 1):
        candidate = update_parameters(theta, grad, lr)
        value = loss(candidate)
        # 丸めで値が変わらない極小の学習率を採用しないため、損失が実際に下がることも要求する。
        if math.isfinite(value) and value < base and value <= base - ARMIJO_C * lr * gg:
            return {"accepted": True, "theta": candidate, "lr": lr, "halvings": halvings}
        lr *= SHRINK
    return {"accepted": False, "theta": list(theta), "lr": lr, "halvings": MAX_HALVINGS}


# {
#   "責務": {"choose_step": "前回の情報があれば BB 式、なければ初期式で学習率を推定し、後退探索で1ステップを決める"},
#   "処理": [
#     "prev が無ければ initial_step で初期の学習率を求める",
#     "prev があれば bb_step で求める。推定できなければ initial_step にフォールバックする",
#     "armijo_step で損失が十分に減る学習率まで縮めて更新する"
#   ],
#   "引数": {
#     "theta": "現在のパラメータ",
#     "grad": "現在の勾配",
#     "loss": "損失関数",
#     "prev": "前回の (θ, 勾配) の組。最初のステップなら None"
#   },
#   "戻り値": {"result": "armijo_step の戻り値と、学習率の推定方法 method（initial または bb）を持つ辞書"},
#   "副作用": {"関数呼び出し": "loss を複数回呼ぶ"},
#   "エラー": {"ValueError": "勾配が零、または長さが合わないとき"}
# }
def choose_step(
    theta: Sequence[float],
    grad: Sequence[float],
    loss: Callable[[List[float]], float],
    prev: Optional[Tuple[Sequence[float], Sequence[float]]] = None,
) -> Dict[str, Any]:
    method = "initial"
    lr_init: Optional[float] = None
    if prev is not None:
        prev_theta, prev_grad = prev
        _check_same_length(theta, prev_theta)
        s = [a - b for a, b in zip(theta, prev_theta)]
        y = [a - b for a, b in zip(grad, prev_grad)]
        try:
            lr_init = bb_step(s, y)
            method = "bb"
        except ValueError:
            lr_init = None
    if lr_init is None:
        lr_init = initial_step(grad)
    result = armijo_step(theta, grad, loss, lr_init)
    result["method"] = method
    return result


# {
#   "責務": {"estimate_tolerance": "同一条件を繰り返し測った雑音から、安全指標の許容量を推定する"},
#   "処理": ["測定値が2件以上あるか検査する", "標準偏差（標本、n−1）を求める", "許容量 = k × 標準偏差 を返す"],
#   "引数": {
#     "samples": "学習していない同じチェックポイントを同じ条件で測った値の並び",
#     "k": "標準偏差の何倍を許容するか（既定は NOISE_K）"
#   },
#   "戻り値": {"tolerance": "許容量（0 以上の数）"},
#   "エラー": {"ValueError": "測定値が2件未満、または非有限の値を含むとき"}
# }
def estimate_tolerance(samples: Sequence[float], k: float = NOISE_K) -> float:
    if len(samples) < 2:
        raise ValueError("雑音の推定には 2 件以上の測定が必要です")
    if not all(math.isfinite(v) for v in samples):
        raise ValueError("測定値は有限な数である必要があります")
    if k < 0 or not math.isfinite(k):
        raise ValueError("係数 k は 0 以上の有限な数である必要があります")
    mean = sum(samples) / len(samples)
    variance = sum((v - mean) ** 2 for v in samples) / (len(samples) - 1)
    return k * math.sqrt(variance)


# {
#   "責務": {"guards_from_noise": "指標ごとの雑音の測定から、decide_adoption に渡す許容量の辞書を作る"},
#   "処理": ["指標名ごとに estimate_tolerance を呼ぶ", "名前から許容量への辞書にする"],
#   "引数": {"noise": "指標名から、同一条件の繰り返し測定値の並びへの辞書"},
#   "戻り値": {"guards": "指標名から許容量への辞書（decide_adoption の guards に渡せる形）"},
#   "エラー": {"ValueError": "いずれかの指標の測定が2件未満のとき"}
# }
def guards_from_noise(noise: Dict[str, Sequence[float]]) -> Dict[str, float]:
    return {name: estimate_tolerance(values) for name, values in noise.items()}
