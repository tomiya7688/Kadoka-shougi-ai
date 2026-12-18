"""Deep CFR（Brown et al. 2019）。game tree を外部サンプリングで走査し、後悔・戦略の標本から2種類のニューラルを学習する。

構成: 後悔ネット（プレイヤーごと）と平均戦略ネット（共有）を別の artifact として持つ。
標本は貯水池（reservoir）に溜め、反復 t の重み t^alpha（後悔）と t^gamma（戦略）で学習する。既定の alpha=gamma=1 は線形 CFR で、DCFR の割引指数の自動選択結果を渡すと、その値を重みに写す（#309）。ネットは tools/learning_core の
residual_mlp を PyTorch で使い、デバイス（CPU/GPU）は learning_core.device が決める。数値計算を自前で代用していない。
"""

from __future__ import annotations

import hashlib
import json
import time
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional

import numpy as np

from .core import load_learning_core
from .features import KeyFeaturizer
from .game_tree import KIND_CHANCE, KIND_TERMINAL, GameTree, exploitability

CHECKPOINT_FORMAT = "namida_deep_cfr_checkpoint v1"
ADAPTER_NOTE = "game tree は C++ の GameRules を展開した JSON。指紋と Adapter の版を checkpoint に記録する"


# {
#   "責務": {"DeepCfrConfig": "Deep CFR の設定を保持する"},
#   "フィールド": {
#     "iterations": "CFR の反復数 T", "traversals": "反復・プレイヤーごとの走査数 K",
#     "reservoir": "貯水池の容量（行数）", "regret_steps": "後悔ネットの1回あたりの更新数",
#     "strategy_steps": "平均戦略ネットの更新数", "batch": "ミニバッチの行数", "lr": "Adam の学習率",
#     "width": "ネットの幅", "depth": "残差ブロック数", "reinit": "毎回ネットを初期化し直すか（論文の方式）",
#     "seed": "乱数の種", "table_baseline": "ネットの代わりに、標本の重み付き平均（表）で後悔・平均戦略を作る。ニューラル近似の誤差を、標本の雑音から切り分ける比較用", "alpha": "後悔ネットの標本の重み t^alpha（線形 CFR は 1。DCFR の後悔の割引指数を写す。#309）", "gamma": "平均戦略ネットの標本の重み t^gamma（線形 CFR は 1。DCFR の戦略和の割引指数を写す。#309）"
#   },
#   "補足": ["既定値は暫定で、Kuhn / Leduc での実測に基づいて調整する（Issue #309）"]
# }
@dataclass(frozen=True)
class DeepCfrConfig:
    iterations: int = 30  # 暫定、Issue #309
    traversals: int = 200  # 暫定、Issue #309
    reservoir: int = 200000  # 暫定、Issue #309
    regret_steps: int = 300  # 暫定、Issue #309
    strategy_steps: int = 1500  # 暫定、Issue #309
    batch: int = 512  # 暫定、Issue #309
    lr: float = 2e-3  # 暫定、Issue #309
    width: int = 32  # 暫定、Issue #309
    depth: int = 2  # 暫定、Issue #309
    reinit: bool = True
    seed: int = 0
    table_baseline: bool = False
    alpha: float = 1.0  # 後悔ネットの標本の重み t^alpha。線形 CFR は 1、DCFR は自動選択の alpha（#309）
    gamma: float = 1.0  # 平均戦略ネットの標本の重み t^gamma。線形 CFR は 1、DCFR は自動選択の gamma（#309）


# {
#   "責務": {"Reservoir": "貯水池サンプリングで標本（情報集合番号・反復・目標ベクトル）を溜める"},
#   "フィールド": {"capacity": "容量", "info": "情報集合番号", "iteration": "反復番号", "target": "目標ベクトル（行動数で埋める）", "size": "有効な行数", "seen": "これまでに見た標本数"},
#   "補足": ["特徴量は情報集合番号から決まるため、番号だけを持ちメモリを節約する"]
# }
class Reservoir:
    # {"責務": {"__init__": "空の貯水池を作る"}, "処理": ["配列を確保する"], "引数": {"capacity": "容量", "width": "目標ベクトルの幅"}, "戻り値": []}
    def __init__(self, capacity: int, width: int) -> None:
        self.capacity = capacity
        self.info = np.zeros(capacity, dtype=np.int32)
        self.iteration = np.zeros(capacity, dtype=np.float32)
        self.target = np.zeros((capacity, width), dtype=np.float32)
        self.size = 0
        self.seen = 0

    # {
    #   "責務": {"add": "標本を1つ加える（満杯なら一様な確率で置き換える）"},
    #   "処理": ["満杯でなければ末尾へ", "満杯なら 0..seen の乱数 j が容量未満なら j 番へ置く"],
    #   "引数": {"rng": "乱数", "info": "情報集合番号", "iteration": "反復番号", "target": "目標ベクトル"},
    #   "戻り値": []
    # }
    def add(self, rng: np.random.Generator, info: int, iteration: int, target: np.ndarray) -> None:
        self.seen += 1
        if self.size < self.capacity:
            slot = self.size
            self.size += 1
        else:
            slot = int(rng.integers(0, self.seen))
            if slot >= self.capacity:
                return
        self.info[slot] = info
        self.iteration[slot] = iteration
        self.target[slot, : len(target)] = target
        self.target[slot, len(target):] = 0.0


# {
#   "責務": {"DeepCfr": "Deep CFR の学習器。走査・標本・ネット学習・評価・checkpoint を持つ"},
#   "フィールド": {
#     "tree": "game tree", "config": "設定", "device": "learning_core のデバイス", "features": "全情報集合の特徴行列",
#     "mask": "全情報集合の合法行動の印", "regret_nets": "プレイヤーごとの後悔ネット", "strategy_net": "平均戦略ネット",
#     "regret_buffers": "プレイヤーごとの後悔の貯水池", "strategy_buffer": "戦略の貯水池", "iteration": "完了した反復数",
#     "node_visits": "走査で訪れた節点の累計"
#   }
# }
class DeepCfr:
    # {
    #   "責務": {"__init__": "学習器を作る"},
    #   "処理": ["learning_core を読む", "特徴行列と合法行動の印を作る", "貯水池とネットを用意する"],
    #   "引数": {"tree": "game tree", "config": "設定", "device": "None なら auto で自動選択（GPU があれば GPU）"},
    #   "戻り値": []
    # }
    def __init__(self, tree: GameTree, config: DeepCfrConfig, device: Optional[Any] = None) -> None:
        dev_mod, _budget_mod, models = load_learning_core()
        self._models = models
        self.tree = tree
        self.config = config
        self.device = device if device is not None else dev_mod.resolve_device("auto")
        self.torch = self.device.torch
        self.featurizer = KeyFeaturizer(tree.info_keys)
        self.width = tree.max_actions()
        self.features = self.featurizer.encode_all(tree.info_keys)
        self.mask = np.zeros((len(tree.info_keys), self.width), dtype=np.float32)
        for i, actions in enumerate(tree.info_actions):
            self.mask[i, : len(actions)] = 1.0
        self.reward_scale = max(1e-9, max(abs(v) for u in tree.utility for v in u))
        self.rng = np.random.default_rng(config.seed)
        self.regret_buffers = [Reservoir(config.reservoir, self.width) for _ in range(2)]
        self.strategy_buffer = Reservoir(config.reservoir, self.width)
        self.regret_nets: List[Any] = [None, None]
        self.strategy_net: Any = None
        self.iteration = 0
        self.node_visits = 0
        self.history: List[Dict[str, Any]] = []
        # chance 節点の累積確率（走査で毎回計算しない）
        self._chance_cumulative = {
            n: list(np.cumsum(tree.probs[n])) for n, k in enumerate(tree.kinds) if k == KIND_CHANCE
        }
        self._features_t = self.torch.as_tensor(self.features, device=self.device.torch_device)
        self._mask_t = self.torch.as_tensor(self.mask, device=self.device.torch_device)

    # {
    #   "責務": {"_new_net": "新しいネットを作る（seed から決まる初期化）"},
    #   "処理": ["torch の乱数を seed で固定する", "residual_mlp を作ってデバイスへ移す"],
    #   "引数": {"seed": "初期化の種"},
    #   "戻り値": {"net": "nn.Module"}
    # }
    def _new_net(self, seed: int) -> Any:
        self.torch.manual_seed(seed)
        spec = self._models.ModelSpec(
            "residual_mlp", (1, 1, self.featurizer.dim), self.width, width=self.config.width, depth=self.config.depth
        )
        return self._models.build_model(spec).to(self.device.torch_device)

    # {
    #   "責務": {"_predict": "全情報集合でネットの出力（行動数分のロジット）を一括で求める"},
    #   "処理": ["勾配なしで全特徴を通す"],
    #   "引数": {"net": "ネット。None なら 0 を返す"},
    #   "戻り値": {"out": "numpy の (情報集合数, 最大行動数)"}
    # }
    def _predict(self, net: Any) -> np.ndarray:
        if net is None:
            return np.zeros_like(self.mask)
        net.eval()
        with self.torch.no_grad():
            logits, _value = net(self._features_t)
        return logits.float().cpu().numpy()

    # {
    #   "責務": {"_weights": "反復番号から標本の重み t^power を作る（DCFR の割引指数を標本の重みへ写す）"},
    #   "処理": ["反復番号を float64 にして power 乗する", "線形 CFR（power=1）では反復番号そのもの"],
    #   "引数": {"iteration": "反復番号の配列（1 始まり）", "power": "重みの指数"},
    #   "戻り値": {"weights": "重みの配列（float32）"}
    # }
    def _weights(self, iteration: np.ndarray, power: float) -> np.ndarray:
        return np.power(iteration.astype(np.float64), power).astype(np.float32)

    # {
    #   "責務": {"_table_mean": "貯水池の標本を情報集合ごとに反復番号の重み t^power で重み付き平均した表を返す（ネットを使わない比較用）"},
    #   "処理": ["情報集合ごとに重み × 目標を足し、重みの和で割る", "標本が無い情報集合は 0"],
    #   "引数": {"buf": "貯水池", "power": "重みの指数（後悔は alpha、戦略は gamma）"},
    #   "戻り値": {"table": "(情報集合数, 最大行動数)"}
    # }
    def _table_mean(self, buf: Reservoir, power: float) -> np.ndarray:
        acc = np.zeros_like(self.mask, dtype=np.float64)
        weight = np.zeros(self.mask.shape[0], dtype=np.float64)
        info = buf.info[: buf.size]
        t = self._weights(buf.iteration[: buf.size], power).astype(np.float64)
        np.add.at(acc, info, t[:, None] * buf.target[: buf.size])
        np.add.at(weight, info, t)
        return (acc / np.maximum(weight, 1e-12)[:, None]).astype(np.float32)

    # {
    #   "責務": {"current_strategy": "プレイヤーの後悔ネットから、後悔マッチングで全情報集合の現在の戦略を作る"},
    #   "処理": ["予測した後悔の正の部分を合法行動だけ取る", "和で割る。和が 0 なら一様"],
    #   "引数": {"player": "0 か 1"},
    #   "戻り値": {"table": "numpy の (情報集合数, 最大行動数)。非合法行動は 0"}
    # }
    def current_strategy(self, player: int) -> np.ndarray:
        raw = self._table_mean(self.regret_buffers[player], self.config.alpha) if self.config.table_baseline else self._predict(self.regret_nets[player])
        advantage = np.maximum(raw, 0.0) * self.mask
        total = advantage.sum(axis=1, keepdims=True)
        uniform = self.mask / self.mask.sum(axis=1, keepdims=True)
        return np.where(total > 1e-12, advantage / np.maximum(total, 1e-12), uniform)

    # {
    #   "責務": {"_sample_index": "累積確率の列から、一様乱数に対応する添字を選ぶ"},
    #   "処理": ["乱数を1つ引き、累積確率が初めて超える位置を返す（末尾は丸め誤差の受け皿）"],
    #   "引数": {"cumulative": "累積確率のリスト（末尾が 1 に近い）"},
    #   "戻り値": {"index": "選んだ添字"}
    # }
    def _sample_index(self, cumulative: List[float]) -> int:
        u = self.rng.random() * cumulative[-1]
        for i, c in enumerate(cumulative):
            if u < c:
                return i
        return len(cumulative) - 1

    # {
    #   "責務": {"_traverse": "外部サンプリングで1回走査し、後悔と戦略の標本を貯水池へ加える"},
    #   "処理": [
    #     "終局は利得を返す", "chance は確率で1つ標本する",
    #     "走査プレイヤーの節点は全行動を訪れ、瞬間的後悔（行動の値 - 戦略の期待値）を標本にする",
    #     "相手の節点は現在の戦略を戦略の標本にし、行動を1つ標本して進む"
    #   ],
    #   "引数": {"node": "節点番号", "player": "走査プレイヤー", "t": "反復番号（1 始まり）", "strategies": "プレイヤーごと・情報集合ごとの現在の戦略（リスト）", "cumulative": "戦略の累積確率（同じ並び）"},
    #   "戻り値": {"value": "走査プレイヤーから見た節点の値（利得の単位）"},
    #   "副作用": {"貯水池": "標本を加える", "node_visits": "訪問数を増やす"}
    # }
    def _traverse(self, node: int, player: int, t: int, strategies: List[List[List[float]]], cumulative: List[List[List[float]]]) -> float:
        tree = self.tree
        self.node_visits += 1
        kind = tree.kinds[node]
        if kind == KIND_TERMINAL:
            return float(tree.utility[node][player])
        if kind == KIND_CHANCE:
            child = tree.children[node][self._sample_index(self._chance_cumulative[node])]
            return self._traverse(child, player, t, strategies, cumulative)
        info = tree.infosets[node]
        acting = tree.players[node]
        sigma = strategies[acting][info]
        if acting == player:
            values = [self._traverse(c, player, t, strategies, cumulative) for c in tree.children[node]]
            baseline = sum(s * v for s, v in zip(sigma, values))
            scale = self.reward_scale
            self.regret_buffers[player].add(self.rng, info, t, np.array([(v - baseline) / scale for v in values]))
            return baseline
        self.strategy_buffer.add(self.rng, info, t, np.array(sigma))
        action = self._sample_index(cumulative[acting][info])
        return self._traverse(tree.children[node][action], player, t, strategies, cumulative)

    # {
    #   "責務": {"_fit_regret": "後悔の貯水池から後悔ネットを学習する（重み t の二乗誤差、合法行動のみ）"},
    #   "処理": ["reinit ならネットを作り直す", "Adam で steps 回、重み付きのミニバッチ損失を最小化する"],
    #   "引数": {"player": "プレイヤー", "seed": "初期化とミニバッチの種"},
    #   "戻り値": {"loss": "最後の10更新の平均損失"},
    #   "副作用": {"regret_nets": "更新する"}
    # }
    def _fit_regret(self, player: int, seed: int) -> float:
        if self.config.table_baseline:
            return float("nan")
        buf = self.regret_buffers[player]
        if buf.size == 0:
            return float("nan")
        if self.config.reinit or self.regret_nets[player] is None:
            self.regret_nets[player] = self._new_net(seed)
        net = self.regret_nets[player]
        net.train()
        opt = self.torch.optim.Adam(net.parameters(), lr=self.config.lr)
        gen = np.random.default_rng(seed)
        dev = self.device.torch_device
        losses = []
        for _ in range(self.config.regret_steps):
            idx = gen.integers(0, buf.size, size=min(self.config.batch, buf.size))
            x = self._features_t[self.torch.as_tensor(buf.info[idx], device=dev).long()]
            y = self.torch.as_tensor(buf.target[idx], device=dev)
            w = self.torch.as_tensor(self._weights(buf.iteration[idx], self.config.alpha), device=dev)
            m = self._mask_t[self.torch.as_tensor(buf.info[idx], device=dev).long()]
            pred, _value = net(x)
            err = ((pred - y) ** 2 * m).sum(dim=1) / m.sum(dim=1)
            loss = (err * w).sum() / w.sum()
            opt.zero_grad()
            loss.backward()
            opt.step()
            losses.append(float(loss.detach().cpu()))
        return float(np.mean(losses[-10:]))

    # {
    #   "責務": {"fit_strategy": "戦略の貯水池から平均戦略ネットを学習する（重み t のソフトラベル交差エントロピー）"},
    #   "処理": ["ネットを作る", "合法行動以外を -inf にした log-softmax と目標の交差エントロピーを重み付きで最小化する"],
    #   "引数": {"seed": "初期化とミニバッチの種"},
    #   "戻り値": {"loss": "最後の10更新の平均損失"},
    #   "副作用": {"strategy_net": "作り直す"}
    # }
    def fit_strategy(self, seed: int) -> float:
        buf = self.strategy_buffer
        if buf.size == 0 or self.config.table_baseline:
            return float("nan")
        self.strategy_net = self._new_net(seed)
        net = self.strategy_net
        net.train()
        opt = self.torch.optim.Adam(net.parameters(), lr=self.config.lr)
        gen = np.random.default_rng(seed)
        dev = self.device.torch_device
        losses = []
        for _ in range(self.config.strategy_steps):
            idx = gen.integers(0, buf.size, size=min(self.config.batch, buf.size))
            info = self.torch.as_tensor(buf.info[idx], device=dev).long()
            x = self._features_t[info]
            y = self.torch.as_tensor(buf.target[idx], device=dev)
            w = self.torch.as_tensor(self._weights(buf.iteration[idx], self.config.gamma), device=dev)
            m = self._mask_t[info]
            logits, _value = net(x)
            logp = self.torch.log_softmax(logits.masked_fill(m == 0, -1e9), dim=1)
            ce = -(y * logp * m).sum(dim=1)
            loss = (ce * w).sum() / w.sum()
            opt.zero_grad()
            loss.backward()
            opt.step()
            losses.append(float(loss.detach().cpu()))
        return float(np.mean(losses[-10:]))

    # {
    #   "責務": {"average_profile": "平均戦略ネットから全情報集合の戦略の組を作る"},
    #   "処理": ["ネットの出力を合法行動だけで softmax する"],
    #   "引数": {},
    #   "戻り値": {"profile": "情報集合ごとの行動確率（行動数分のリスト）"},
    #   "エラー": {"RuntimeError": "平均戦略ネットが未学習"}
    # }
    def average_profile(self) -> List[List[float]]:
        if self.config.table_baseline:
            mean = self._table_mean(self.strategy_buffer, self.config.gamma) * self.mask
            total = mean.sum(axis=1, keepdims=True)
            uniform = self.mask / self.mask.sum(axis=1, keepdims=True)
            prob = np.where(total > 1e-12, mean / np.maximum(total, 1e-12), uniform)
            return [prob[i, : len(a)].tolist() for i, a in enumerate(self.tree.info_actions)]
        if self.strategy_net is None:
            raise RuntimeError("平均戦略ネットが未学習です（fit_strategy を先に呼ぶ）")
        logits = self._predict(self.strategy_net)
        logits = np.where(self.mask > 0, logits, -1e9)
        logits = logits - logits.max(axis=1, keepdims=True)
        prob = np.exp(logits) * self.mask
        prob = prob / prob.sum(axis=1, keepdims=True)
        return [prob[i, : len(a)].tolist() for i, a in enumerate(self.tree.info_actions)]

    # {
    #   "責務": {"current_profile": "両プレイヤーの現在の戦略を、手番の持ち主の表から集めた戦略の組にする"},
    #   "処理": ["情報集合ごとに手番のプレイヤーの戦略表の行を取る"],
    #   "引数": {},
    #   "戻り値": {"profile": "情報集合ごとの行動確率"}
    # }
    def current_profile(self) -> List[List[float]]:
        tables = [self.current_strategy(0), self.current_strategy(1)]
        return [tables[p][i, : len(a)].tolist() for i, (p, a) in enumerate(zip(self.tree.info_players, self.tree.info_actions))]

    # {
    #   "責務": {"step": "Deep CFR を1反復進める（両プレイヤーを走査し、後悔ネットを更新する）"},
    #   "処理": ["反復番号を進める", "プレイヤーごとに現在の戦略表を作り、K 回走査する", "後悔ネットを学習し直す"],
    #   "引数": {},
    #   "戻り値": {"losses": "プレイヤーごとの後悔ネットの損失"},
    #   "副作用": {"貯水池・後悔ネット・node_visits・iteration": "更新する"}
    # }
    def step(self) -> List[float]:
        t = self.iteration + 1
        losses = []
        for player in (0, 1):
            tables = [self.current_strategy(0), self.current_strategy(1)]
            # 走査で使う戦略はリストと累積確率にしておく（numpy の細かい参照を避ける）
            strategies = [
                [tables[p][i, : len(a)].tolist() for i, a in enumerate(self.tree.info_actions)] for p in (0, 1)
            ]
            cumulative = [[list(np.cumsum(row)) for row in strategies[p]] for p in (0, 1)]
            for _ in range(self.config.traversals):
                self._traverse(0, player, t, strategies, cumulative)
            losses.append(self._fit_regret(player, self.config.seed * 1000003 + t * 7 + player))
        self.iteration = t
        return losses

    # {
    #   "責務": {"train": "反復を進め、指定の間隔で平均戦略ネットを作って搾取可能性を測る"},
    #   "処理": ["step を iterations まで繰り返す", "evaluate_every ごと・最後に平均戦略ネットを学習して搾取可能性と現在の戦略の搾取可能性を履歴に書く"],
    #   "引数": {"until": "この反復数まで進める", "evaluate_every": "評価の間隔"},
    #   "戻り値": {"history": "評価の履歴"},
    #   "副作用": {"history": "追記する"}
    # }
    def train(self, until: int, evaluate_every: int) -> List[Dict[str, Any]]:
        start = time.time()
        while self.iteration < until:
            losses = self.step()
            if self.iteration % evaluate_every == 0 or self.iteration == until:
                strategy_loss = self.fit_strategy(self.config.seed * 1000003 + self.iteration * 11)
                record = {
                    "iteration": self.iteration,
                    "node_visits": self.node_visits,
                    "regret_loss": losses,
                    "strategy_loss": strategy_loss,
                    "exploitability_average": exploitability(self.tree, self.average_profile()),
                    "exploitability_current": exploitability(self.tree, self.current_profile()),
                    "seconds": time.time() - start,
                }
                self.history.append(record)
        return self.history

    # {
    #   "責務": {"save": "全状態（設定・反復・乱数・貯水池・ネット・game の指紋）を checkpoint の dir へ書く"},
    #   "処理": ["メタ情報を JSON で書く", "貯水池を npz で書く", "後悔ネットと平均戦略ネットを別ファイルで書く（artifact の分離）"],
    #   "引数": {"directory": "保存先の dir"},
    #   "戻り値": [],
    #   "副作用": {"ファイルシステム": "dir に meta.json・reservoirs.npz・regret_net_p0.pt・regret_net_p1.pt・strategy_net.pt を書く"}
    # }
    def save(self, directory: Path) -> None:
        directory.mkdir(parents=True, exist_ok=True)
        meta = {
            "format": CHECKPOINT_FORMAT,
            "game_fingerprint": self.tree.fingerprint,
            "adapter_version": self.tree.adapter_version,
            "config": asdict(self.config),
            "iteration": self.iteration,
            "node_visits": self.node_visits,
            "rng_state": self.rng.bit_generator.state,
            "buffer_sizes": [b.size for b in (*self.regret_buffers, self.strategy_buffer)],
            "buffer_seen": [b.seen for b in (*self.regret_buffers, self.strategy_buffer)],
            "history": self.history,
        }
        (directory / "meta.json").write_text(json.dumps(meta), encoding="utf-8")
        arrays = {}
        for name, buf in (("r0", self.regret_buffers[0]), ("r1", self.regret_buffers[1]), ("s", self.strategy_buffer)):
            arrays[f"{name}_info"] = buf.info[: buf.size]
            arrays[f"{name}_iter"] = buf.iteration[: buf.size]
            arrays[f"{name}_target"] = buf.target[: buf.size]
        np.savez(directory / "reservoirs.npz", **arrays)
        for name, net in (("regret_net_p0", self.regret_nets[0]), ("regret_net_p1", self.regret_nets[1]), ("strategy_net", self.strategy_net)):
            if net is not None:
                self.torch.save(net.state_dict(), directory / f"{name}.pt")

    # {
    #   "責務": {"load": "checkpoint から全状態を戻す"},
    #   "処理": ["メタ情報の版・指紋・設定を検査する", "乱数・貯水池・ネットを戻す"],
    #   "引数": {"directory": "checkpoint の dir"},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "版・game の指紋・設定が一致しない"},
    #   "副作用": {"自身の全状態": "置き換える"}
    # }
    def load(self, directory: Path) -> None:
        meta = json.loads((directory / "meta.json").read_text(encoding="utf-8"))
        if meta["format"] != CHECKPOINT_FORMAT:
            raise ValueError(f"checkpoint の版が違います: {meta['format']}")
        if meta["game_fingerprint"] != self.tree.fingerprint:
            raise ValueError("checkpoint の game の指紋が現在のゲームと一致しません")
        if meta["config"] != asdict(self.config):
            raise ValueError("checkpoint の設定が現在の設定と一致しません")
        self.iteration = meta["iteration"]
        self.node_visits = meta["node_visits"]
        self.rng.bit_generator.state = meta["rng_state"]
        self.history = meta["history"]
        data = np.load(directory / "reservoirs.npz")
        for name, buf, seen in zip(("r0", "r1", "s"), (*self.regret_buffers, self.strategy_buffer), meta["buffer_seen"]):
            n = len(data[f"{name}_info"])
            buf.info[:n] = data[f"{name}_info"]
            buf.iteration[:n] = data[f"{name}_iter"]
            buf.target[:n] = data[f"{name}_target"]
            buf.size, buf.seen = n, seen
        for index, name in enumerate(("regret_net_p0", "regret_net_p1")):
            path = directory / f"{name}.pt"
            if path.exists():
                self.regret_nets[index] = self._new_net(0)
                self.regret_nets[index].load_state_dict(self.torch.load(path, map_location=self.device.torch_device, weights_only=True))
        path = directory / "strategy_net.pt"
        if path.exists():
            self.strategy_net = self._new_net(0)
            self.strategy_net.load_state_dict(self.torch.load(path, map_location=self.device.torch_device, weights_only=True))

    # {
    #   "責務": {"state_digest": "再開の一致確認用に、反復・貯水池・ネットの重みの SHA-256 を返す"},
    #   "処理": ["反復数と貯水池の内容とネットの state_dict をハッシュする"],
    #   "引数": {},
    #   "戻り値": {"digest": "16 進文字列"}
    # }
    def state_digest(self) -> str:
        h = hashlib.sha256()
        h.update(str(self.iteration).encode())
        for buf in (*self.regret_buffers, self.strategy_buffer):
            h.update(buf.info[: buf.size].tobytes())
            h.update(buf.target[: buf.size].tobytes())
        for net in (*self.regret_nets, self.strategy_net):
            if net is None:
                continue
            state = net.state_dict()
            for name in sorted(state):
                h.update(np.ascontiguousarray(state[name].detach().float().cpu().numpy()).tobytes())
        return h.hexdigest()
