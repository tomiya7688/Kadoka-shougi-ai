"""失敗から評価関数の重みを学習する部分（Issue #310 の focused retraining と exploiter）。

学習は PyTorch で行い、デバイスと資源は tools/learning_core の device.py と budget.py を使う（GPU があれば GPU、無ければ CPU）。
学習する対象は、Core の評価項目 6 つの重み（線形、6 個）。深い探索の最善手を教師にし、手を指した後の局面の評価項目の値から、
1 手読みの手の選び方（softmax）が教師の手を選ぶように重みを調整する。
"""

from __future__ import annotations

import hashlib
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Mapping, Sequence

REPO_TOOLS = Path(__file__).resolve().parents[1]
if str(REPO_TOOLS) not in sys.path:
    sys.path.insert(0, str(REPO_TOOLS))

from learning_core.budget import ResourceBudget, apply_budget  # noqa: E402
from learning_core.device import Device, resolve_device  # noqa: E402

from core_adapter import FEATURE_TERMS, CoreAdapter  # noqa: E402
from curriculum import MIX_KEYS, split_batch  # noqa: E402

# 既定の重み（material=1, king_safety=1、他は 0）。学習の出発点と正則化の中心。
DEFAULT_WEIGHTS = (1.0, 1.0, 0.0, 0.0, 0.0, 0.0)
# 評価値の尺度（センチポーン）。softmax の温度に使う。仮の値: #310
SCORE_SCALE = 100.0
# 整数の重みへ直すときの倍率。探索は重みの比だけに依存するので、倍率は結果を変えない。仮の値: #310
SPEC_SCALE = 20
# 学習の既定値。仮の値: #310
DEFAULT_STEPS = 300
DEFAULT_LR = 0.02
DEFAULT_L2 = 0.02
DEFAULT_BATCH = 256


# {
#   "責務": {"Example": "学習の 1 例（局面、教師の手、各合法手を指した後の特徴量）を保持する"},
#   "フィールド": {
#     "sfen": "局面",
#     "label": "教師の手（深い探索の最善手）",
#     "moves": "合法手（整列済み）",
#     "features": "手ごとの特徴量（評価項目 6 つの値、指した後の相手側の視点）",
#     "label_index": "教師の手の添字"
#   }
# }
@dataclass(frozen=True)
class Example:
    sfen: str
    label: str
    moves: tuple[str, ...]
    features: tuple[tuple[int, ...], ...]
    label_index: int


# {
#   "責務": {"build_example": "局面を深い探索で教師付けし、特徴量を付けて学習の 1 例にする"},
#   "処理": ["終局なら None", "深い探索（既定の評価関数）の最善手を教師とする", "合法手ごとの特徴量を求める"],
#   "引数": {"core": "CoreAdapter", "sfen": "局面", "deep_depth": "教師の探索の深さ", "nodes": "ノード上限"},
#   "戻り値": {"example": "Example。教師の手が無い（合法手が無い）なら None"}
# }
def build_example(core: CoreAdapter, sfen: str, deep_depth: int, nodes: int) -> Example | None:
    if core.is_terminal(sfen):
        return None
    deep = core.search(sfen, deep_depth, nodes)
    table = core.features(sfen)
    if deep.bestmove == "resign" or deep.bestmove not in table:
        return None
    moves = tuple(sorted(table))
    return Example(
        sfen=sfen,
        label=deep.bestmove,
        moves=moves,
        features=tuple(table[move] for move in moves),
        label_index=moves.index(deep.bestmove),
    )


# {
#   "責務": {"weights_to_spec": "重み（実数 6 個）を、エンジンの EvalTerms の spec（整数の重み）にする"},
#   "処理": ["SPEC_SCALE 倍して丸める", "絶対値 100000 以下に収める", "6 項目すべてを名前=重み の形で並べる"],
#   "引数": {"weights": "実数の重み 6 個"},
#   "戻り値": {"spec": "spec 文字列"},
#   "エラー": {"ValueError": "重みの数が 6 でないとき"}
# }
def weights_to_spec(weights: Sequence[float]) -> str:
    if len(weights) != len(FEATURE_TERMS):
        raise ValueError("重みは評価項目と同じ 6 個で指定してください")
    parts = []
    for name, value in zip(FEATURE_TERMS, weights):
        integer = max(-100000, min(100000, int(round(value * SPEC_SCALE))))
        parts.append(f"{name}={integer}")
    return ",".join(parts)


# {
#   "責務": {"make_device": "学習のデバイスと資源（スレッド、メモリ）を学習基盤の規則で決める"},
#   "処理": ["資源の上限を環境へ適用する", "デバイスを auto / cpu / gpu の指定から決める"],
#   "引数": {"requested": "auto / cpu / gpu / None", "threads": "スレッド数", "memory_mb": "メモリ上限（MiB）", "work_dir": "作業ディレクトリ"},
#   "戻り値": {"device": "learning_core の Device"},
#   "副作用": ["環境変数を書く", "torch のスレッド数を揃える"]
# }
def make_device(requested: str | None, threads: int, memory_mb: int, work_dir: Path) -> Device:
    budget = ResourceBudget(threads=threads, memory_limit_mb=memory_mb, work_dir=work_dir)
    apply_budget(budget)
    device = resolve_device(requested)
    device.torch.set_num_threads(threads)
    return device


# {
#   "責務": {"_pad": "例の一覧を、手の数をそろえたテンソルにする（足りない手は無効の印を付ける）"},
#   "引数": {"device": "Device", "examples": "Example の一覧"},
#   "戻り値": {"tensors": "(特徴量 [N, M, 6], 有効な手の印 [N, M], 教師の添字 [N])"}
# }
def _pad(device: Device, examples: Sequence[Example]) -> tuple[Any, Any, Any]:
    torch = device.torch
    width = max(len(example.moves) for example in examples)
    features = torch.zeros((len(examples), width, len(FEATURE_TERMS)), dtype=torch.float32)
    valid = torch.zeros((len(examples), width), dtype=torch.bool)
    labels = torch.zeros(len(examples), dtype=torch.long)
    for row, example in enumerate(examples):
        count = len(example.moves)
        features[row, :count] = torch.tensor(example.features, dtype=torch.float32)
        valid[row, :count] = True
        labels[row] = example.label_index
    return features.to(device.torch_device), valid.to(device.torch_device), labels.to(device.torch_device)


# {
#   "責務": {"LearnResult": "学習の結果（重み、損失の履歴、デバイスの記録、使った例の件数）を保持する"},
#   "フィールド": {"weights": "学習後の重み 6 個", "losses": "ステップごとの交差エントロピー（正則化を除く。間引き）", "device": "デバイスの記録", "pool_draws": "区分ごとに引いた例の延べ件数"}
# }
@dataclass(frozen=True)
class LearnResult:
    weights: tuple[float, ...]
    losses: tuple[float, ...]
    device: Mapping[str, Any]
    pool_draws: Mapping[str, int]


# {
#   "責務": {"train_weights": "区分ごとの例の集まりから、カリキュラムの比率で小バッチを引き、重みを学習する"},
#   "処理": [
#     "空の区分の件数は通常の再生へ回す（それも空なら全区分から均等に引く）",
#     "各ステップで split_batch の件数だけ各区分から引く（seed で再現する）",
#     "手の選び方（softmax）の教師の手への交差エントロピーに、既定の重みへの L2 正則化を足して Adam で更新する"
#   ],
#   "引数": {
#     "device": "Device", "pools": "区分名から Example の一覧への対応", "mix": "区分名から比率への対応",
#     "steps": "更新の回数", "batch": "小バッチの大きさ", "lr": "学習率", "l2": "既定の重みへの引き戻しの強さ",
#     "init": "出発点の重み", "center": "正則化の中心", "seed": "乱数の seed"
#   },
#   "戻り値": {"result": "LearnResult"},
#   "エラー": {"ValueError": "例がまったく無いとき"}
# }
def train_weights(
    device: Device,
    pools: Mapping[str, Sequence[Example]],
    mix: Mapping[str, float],
    steps: int = DEFAULT_STEPS,
    batch: int = DEFAULT_BATCH,
    lr: float = DEFAULT_LR,
    l2: float = DEFAULT_L2,
    init: Sequence[float] = DEFAULT_WEIGHTS,
    center: Sequence[float] = DEFAULT_WEIGHTS,
    seed: int = 0,
) -> LearnResult:
    torch = device.torch
    names = [name for name in MIX_KEYS if pools.get(name)]
    if not names:
        raise ValueError("学習する例がありません")
    # 区分ごとのテンソルを作る。
    tensors = {name: _pad(device, pools[name]) for name in names}
    generator = torch.Generator().manual_seed(seed)
    weights = torch.tensor(list(init), dtype=torch.float32, device=device.torch_device, requires_grad=True)
    anchor = torch.tensor(list(center), dtype=torch.float32, device=device.torch_device)
    optimizer = torch.optim.Adam([weights], lr=lr)
    losses: list[float] = []
    draws = {name: 0 for name in MIX_KEYS}
    for step in range(steps):
        counts = split_batch(batch, mix)
        # 空の区分の件数を、通常の再生（無ければ最初の区分）へ回す。
        spill = sum(counts[name] for name in MIX_KEYS if name not in names)
        target = "general_replay" if "general_replay" in names else names[0]
        picked_features, picked_valid, picked_labels = [], [], []
        for name in names:
            count = counts[name] + (spill if name == target else 0)
            if count == 0:
                continue
            features, valid, labels = tensors[name]
            index = torch.randint(0, features.shape[0], (count,), generator=generator).to(device.torch_device)
            picked_features.append(features[index])
            picked_valid.append(valid[index])
            picked_labels.append(labels[index])
            draws[name] += count
        width = max(item.shape[1] for item in picked_features)
        features = torch.cat([_widen(torch, item, width, 0.0) for item in picked_features])
        valid = torch.cat([_widen(torch, item, width, False) for item in picked_valid])
        labels = torch.cat(picked_labels)
        # 手を指した後は相手側の視点の評価なので、指した側の評価は符号を反転する。
        logits = -(features @ weights) / SCORE_SCALE
        logits = logits.masked_fill(~valid, float("-inf"))
        cross_entropy = torch.nn.functional.cross_entropy(logits, labels)
        loss = cross_entropy + l2 * torch.sum((weights - anchor) ** 2)
        optimizer.zero_grad()
        loss.backward()
        optimizer.step()
        if step % 10 == 0 or step == steps - 1:
            losses.append(float(cross_entropy.detach().cpu()))
    final = tuple(float(value) for value in weights.detach().cpu().tolist())
    return LearnResult(weights=final, losses=tuple(losses), device=device.describe(), pool_draws=draws)


# {
#   "責務": {"_widen": "テンソルの手の次元を、指定の幅まで詰め物で広げる"},
#   "引数": {"torch": "torch", "tensor": "[N, M, ...] または [N, M]", "width": "広げた後の幅", "fill": "詰め物の値"},
#   "戻り値": {"tensor": "広げたテンソル"}
# }
def _widen(torch: Any, tensor: Any, width: int, fill: Any) -> Any:
    missing = width - tensor.shape[1]
    if missing == 0:
        return tensor
    shape = list(tensor.shape)
    shape[1] = missing
    pad = torch.full(shape, fill, dtype=tensor.dtype, device=tensor.device)
    return torch.cat([tensor, pad], dim=1)


# {
#   "責務": {"accuracy": "設定（深さ・評価関数の spec）の探索が、教師の手を選ぶ割合を求める"},
#   "処理": ["各局面を設定で探索する", "最善手が教師の手と同じ割合を数える"],
#   "引数": {"core": "CoreAdapter", "examples": "Example の一覧", "spec": "評価関数の spec", "depth": "探索の深さ", "nodes": "ノード上限"},
#   "戻り値": {"rate": "一致の割合（0 から 1）。例が無ければ None"}
# }
def accuracy(core: CoreAdapter, examples: Sequence[Example], spec: str, depth: int, nodes: int) -> float | None:
    if not examples:
        return None
    hit = sum(1 for example in examples if core.search(example.sfen, depth, nodes, spec).bestmove == example.label)
    return hit / len(examples)


# {
#   "責務": {"recurrence": "失敗の局面で、設定の探索が元の失敗の手を再び選ぶ割合を求める"},
#   "引数": {"core": "CoreAdapter", "failures": "(Example, 元の失敗の手) の一覧", "spec": "評価関数の spec", "depth": "探索の深さ", "nodes": "ノード上限"},
#   "戻り値": {"rate": "再発の割合（0 から 1）。失敗が無ければ None"}
# }
def recurrence(core: CoreAdapter, failures: Sequence[tuple[Example, str]], spec: str, depth: int, nodes: int) -> float | None:
    if not failures:
        return None
    hit = sum(1 for example, bad in failures if core.search(example.sfen, depth, nodes, spec).bestmove == bad)
    return hit / len(failures)


# {
#   "責務": {"split_of_state": "局面の識別から split（training、heldout、regression）を決める。親の局面ごとに決まる"},
#   "引数": {"sfen": "局面"},
#   "戻り値": {"split": "training（70%）、heldout（15%）、regression（15%）のいずれか"}
# }
def split_of_state(sfen: str) -> str:
    parts = " ".join(sfen.split()[:3])
    value = int.from_bytes(hashlib.sha256(parts.encode("utf-8")).digest()[:8], "big") / float(1 << 64)
    if value < 0.7:
        return "training"
    if value < 0.85:
        return "heldout"
    return "regression"
