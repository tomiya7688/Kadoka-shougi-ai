"""参照テンプレートの既定値を、小さな合成データで測る（Issue #66）。

使い方: taskset -c 0 python3 -m tools.learning_core.template_probe <section>
section は lr・batch・weight_decay・value_weight・epochs・combined・td・memory のいずれか。結果は JSON を 1 行で出力する。
"""

from __future__ import annotations

import json
import resource
import sys
from typing import Any, Dict, List, Sequence, Tuple

import numpy as np
import torch

from .lr_estimator import estimate_learning_rate, fit_validation_losses
from .models import ModelSpec, build_model

SEEDS = (0, 1, 2)
ROWS = 1536
# 合成データ用の小さな盤面モデル。方策の全結合層が少ない行数でも学べるように 5x5 にする。
SPEC = ModelSpec("resnet", (4, 5, 5), 25, width=16, depth=2)
TD_STATES = 19


# {
#   "責務": {"make_board_data": "学習できる規則を持つ、盤面の方策と価値の合成データを作る"},
#   "処理": [
#     "0/1 の面を乱数で作る",
#     "マスごとに共通の重みで点を付け、点の softmax から 1 手（マス）を抽選する",
#     "面ごとの駒数の線形和から価値を作る"
#   ],
#   "引数": {"seed": "乱数種", "rows": "行数"},
#   "戻り値": {"data": "(x, pi, v)"}
# }
def make_board_data(seed: int, rows: int = ROWS) -> Tuple[np.ndarray, np.ndarray, np.ndarray]:
    rng = np.random.default_rng([seed, 11])
    planes, height, width = SPEC.in_shape
    boards = (rng.random((rows, planes, height * width)) < 0.2).astype(np.float32)
    weights = np.array([3.0, 1.5, -1.5, -3.0])
    logits = np.einsum("npc,p->nc", boards, weights)
    prob = np.exp(logits - logits.max(axis=1, keepdims=True))
    prob /= prob.sum(axis=1, keepdims=True)
    move = (prob.cumsum(axis=1) > rng.random((rows, 1))).argmax(axis=1)
    pi = np.eye(SPEC.policy_dim, dtype=np.float32)[move]
    counts = boards.sum(axis=2) - 0.2 * height * width
    v = np.tanh(counts @ weights / 20.0).astype(np.float32)
    return boards.reshape(rows, -1), pi, v


# {
#   "責務": {"_mean_losses": "複数の seed で同じ設定を学習し、エポックごとの平均検証損失を返す"},
#   "処理": ["seed ごとに合成データを作って学習する", "エポックごとに平均する"],
#   "引数": {"lr": "学習率", "batch_size": "バッチ", "weight_decay": "重み減衰", "value_weight": "価値の重み", "epochs": "エポック数"},
#   "戻り値": {"losses": "エポックごとの平均"}
# }
def _mean_losses(lr: float, batch_size: int, weight_decay: float, value_weight: float, epochs: int) -> List[float]:
    runs = [
        fit_validation_losses(*make_board_data(s), SPEC, lr=lr, batch_size=batch_size, weight_decay=weight_decay,
                              value_weight=value_weight, epochs=epochs, seed=s)
        for s in SEEDS
    ]
    return [float(np.mean(col)) for col in zip(*runs)]


# {
#   "責務": {"chain_true_values": "合成の対局（左右に動く一次元の盤。右端が勝ち、左端が負け）の真の価値を解く"},
#   "処理": ["各状態の価値が隣の状態の平均になる連立一次方程式を解く"],
#   "引数": {},
#   "戻り値": {"values": "状態ごとの期待結果（割引なし）"}
# }
def chain_true_values() -> np.ndarray:
    a = np.eye(TD_STATES)
    b = np.zeros(TD_STATES)
    for s in range(TD_STATES):
        for n in (s - 1, s + 1):
            if n < 0:
                b[s] -= 0.5
            elif n >= TD_STATES:
                b[s] += 0.5
            else:
                a[s, n] -= 0.5
    return np.linalg.solve(a, b)


# {
#   "責務": {"td_value_error": "合成の対局で TD(lambda) の価値学習を行い、真の価値との二乗誤差を返す"},
#   "処理": [
#     "中央から左右に等確率で動く対局を生成する",
#     "現在の小さな MLP の値から後ろ向きに lambda 収益を作り、AdamW で 1 局ずつ回帰する",
#     "全状態の値と真の価値の二乗誤差を返す"
#   ],
#   "引数": {"discount": "割引率", "trace_decay": "減衰係数", "lr": "学習率", "seed": "seed", "games": "対局数"},
#   "戻り値": {"error": "二乗誤差の平均"}
# }
def td_value_error(discount: float, trace_decay: float, lr: float, seed: int, games: int = 200) -> float:
    rng = np.random.default_rng([seed, 5])
    torch.manual_seed(seed)
    model = torch.nn.Sequential(torch.nn.Linear(TD_STATES, 32), torch.nn.ReLU(), torch.nn.Linear(32, 1), torch.nn.Tanh())
    opt = torch.optim.AdamW(model.parameters(), lr=lr, weight_decay=0.0)
    eye = torch.eye(TD_STATES)
    for _ in range(games):
        state, path = TD_STATES // 2, []
        while 0 <= state < TD_STATES:
            path.append(state)
            state += 1 if rng.random() < 0.5 else -1
        result = 1.0 if state >= TD_STATES else -1.0
        values = model(eye[path])[:, 0]
        with torch.no_grad():
            targets = values.detach().clone()
            targets[-1] = result
            for t in range(len(path) - 2, -1, -1):
                targets[t] = discount * ((1 - trace_decay) * values[t + 1] + trace_decay * targets[t + 1])
        loss = ((values - targets) ** 2).mean()
        opt.zero_grad(set_to_none=True)
        loss.backward()
        opt.step()
    with torch.no_grad():
        predicted = model(eye)[:, 0].numpy()
    return float(np.mean((predicted - chain_true_values()) ** 2))


# {
#   "責務": {"_td_mean": "複数の seed の TD 誤差の平均を返す"},
#   "処理": ["seed ごとに td_value_error を呼んで平均する"],
#   "引数": {"discount": "割引率", "trace_decay": "減衰係数", "lr": "学習率"},
#   "戻り値": {"error": "平均"}
# }
def _td_mean(discount: float, trace_decay: float, lr: float) -> float:
    return float(np.mean([td_value_error(discount, trace_decay, lr, s) for s in SEEDS]))


# {
#   "責務": {"run_section": "指定した項目の測定を実行する"},
#   "処理": ["項目ごとの候補を測り、値と検証損失の一覧を返す", "盤面の項目はエポックごとの最小の検証損失（早期打ち切り相当）で比べる"],
#   "引数": {"section": "lr・batch・weight_decay・value_weight・epochs・combined・td・memory"},
#   "戻り値": {"result": "JSON にできる辞書"},
#   "エラー": {"ValueError": "未知の項目"}
# }
def run_section(section: str) -> Dict[str, Any]:
    if section == "lr":
        out: Dict[str, Any] = {}
        for name, value_weight in (("supervised_policy", 0.0), ("policy_value_baseline", 1.0)):
            grid = {str(lr): min(_mean_losses(lr, 256, 1e-4, value_weight, 15))
                    for lr in (3e-4, 1e-3, 3e-3, 1e-2, 3e-2)}
            estimated, _ = estimate_learning_rate(*make_board_data(0), SPEC, value_weight=value_weight, epochs=3, seed=0)
            out[name] = {"grid_best_epoch_loss": grid, "auto_estimate_seed0": estimated}
        return out
    if section == "batch":
        return {str(b): min(_mean_losses(3e-3, b, 1e-4, 1.0, 15)) for b in (16, 64, 256, 1024)}
    if section == "weight_decay":
        return {str(w): min(_mean_losses(3e-3, 256, w, 1.0, 15)) for w in (0.0, 1e-5, 1e-4, 1e-3, 1e-2)}
    if section == "value_weight":
        return {str(w): min(_mean_losses(3e-3, 256, 1e-4, w, 15)) for w in (0.0, 0.5, 1.0, 2.0, 5.0)}
    if section == "epochs":
        losses = _mean_losses(3e-3, 256, 1e-4, 0.0, 30)
        return {"losses": losses, "best_epoch": int(np.argmin(losses)) + 1}
    if section == "combined":
        supervised = _mean_losses(1e-2, 256, 1e-4, 0.0, 15)
        return {
            "supervised_v2_losses": supervised, "supervised_v2_best_epoch": int(np.argmin(supervised)) + 1,
            "policy_value_v1": min(_mean_losses(1e-3, 256, 1e-4, 1.0, 15)),
            "policy_value_v2": min(_mean_losses(1e-2, 256, 1e-4, 5.0, 15)),
        }
    if section == "td":
        lrs = {str(lr): _td_mean(1.0, 0.8, lr) for lr in (1e-4, 1e-3, 3e-3, 1e-2, 3e-2, 1e-1)}
        best_lr = float(min(lrs, key=lrs.get))
        grid = {f"{g},{l}": _td_mean(g, l, best_lr) for g in (0.9, 0.95, 0.99, 1.0) for l in (0.0, 0.5, 0.8, 0.9, 1.0)}
        return {"lr": lrs, "best_lr": best_lr, "discount_trace": grid}
    if section == "memory":
        spec = ModelSpec("resnet", (44, 9, 9), 2187)
        model = build_model(spec)
        opt = torch.optim.AdamW(model.parameters())
        before = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        logits, value = model(torch.zeros(256, 44 * 81))
        (logits.sum() + value.sum()).backward()
        opt.step()
        after = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
        return {"parameters": sum(p.numel() for p in model.parameters()),
                "peak_rss_before_mb": before // 1024, "peak_rss_after_mb": after // 1024}
    raise ValueError(f"未知の項目です: {section}")


# {
#   "責務": {"main": "CLI。項目を 1 つ測って JSON を出力する"},
#   "処理": ["1 スレッドに固定する", "測定して出力する"],
#   "引数": {"argv": "引数列"},
#   "戻り値": {"exit_code": "成功は 0、引数の誤りは 2"}
# }
def main(argv: Sequence[str]) -> int:
    if len(argv) != 2:
        print("使い方: python3 -m tools.learning_core.template_probe <section>", file=sys.stderr)
        return 2
    torch.set_num_threads(1)
    try:
        result = run_section(argv[1])
    except ValueError as error:
        print(error, file=sys.stderr)
        return 2
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
