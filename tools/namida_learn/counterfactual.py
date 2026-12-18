"""完全情報ゲーム向けの反実仮想学習（Game Adapter 無し）。

入力は配列だけで、ゲームの規則を知らない。局面の特徴・合法手・実際に選んだ手・各候補の評価値（欠損あり）・信頼度・出所から、
「選ばなかった手の後悔」を目標にして方策を学習する。観測した手を正解ラベルとして扱う模倣（OFF）と並べて比べられる。
モデルは tools/learning_core の residual_mlp（PyTorch）。デバイスは learning_core.device が選ぶ（GPU があれば GPU）。
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from typing import Any, List, Optional, Tuple

import numpy as np

from .core import load_learning_core

DATASET_FORMAT = "namida_counterfactual_dataset v1"
MODES = ("imitation", "outcome_imitation", "regret_policy", "q_regression")


# {
#   "責務": {"CounterfactualDataset": "反実仮想の学習データ（共通 Dataset の項目のうち完全情報で使うもの）を配列で持つ"},
#   "フィールド": {
#     "game": "ゲーム名", "model_version": "標本を作った方策・checkpoint の版", "x": "局面の特徴 (N, F)", "legal": "合法手の印 (N, A)",
#     "actual": "実際に選んだ手。観測が無ければ -1 (N,)", "q": "候補の評価値 (N, A)。未評価は NaN（捏造しない）",
#     "confidence": "評価の信頼度 0〜1 (N, A)。未評価は 0", "source": "評価の出所の番号 (N, A)。未評価は -1", "sources": "出所の名前の一覧",
#     "depth": "評価に使った探索の深さ (N, A)。無ければ -1", "outcome": "実際の対局結果（手番側の視点 -1〜1）。無ければ NaN (N,)",
#     "actual_value": "実際の手の推定値。無ければ NaN (N,)"
#   },
#   "補足": ["情報集合・到達確率は完全情報では意味を持たないため、この型には置かない（捏造しない）"]
# }
@dataclass
class CounterfactualDataset:
    game: str
    model_version: str
    x: np.ndarray
    legal: np.ndarray
    actual: np.ndarray
    q: np.ndarray
    confidence: np.ndarray
    source: np.ndarray
    sources: List[str]
    depth: np.ndarray
    outcome: np.ndarray
    actual_value: np.ndarray

    # {"責務": {"validate": "配列の形・範囲・整合を検査する"}, "処理": ["形を揃える", "合法でない手に評価が付いていないか調べる", "信頼度の範囲を調べる"], "引数": {}, "戻り値": [], "エラー": {"ValueError": "形や整合が合わない"}}
    def validate(self) -> None:
        n, a = self.legal.shape
        for name in ("q", "confidence", "source", "depth"):
            if getattr(self, name).shape != (n, a):
                raise ValueError(f"{name} の形が合いません")
        if self.x.shape[0] != n or self.actual.shape != (n,) or self.outcome.shape != (n,) or self.actual_value.shape != (n,):
            raise ValueError("行数が合いません")
        known = ~np.isnan(self.q)
        if np.any(known & ~self.legal):
            raise ValueError("合法でない手に評価値が付いています")
        if np.any(self.confidence[known] < 0) or np.any(self.confidence[known] > 1):
            raise ValueError("信頼度は 0〜1 です")
        if np.any(self.confidence[~known] != 0):
            raise ValueError("未評価の候補に信頼度が付いています")
        seen = self.actual >= 0
        if np.any(~self.legal[np.arange(n)[seen], self.actual[seen]]):
            raise ValueError("実際の手が合法でありません")

    # {
    #   "責務": {"save": "データセットを npz へ書く（未評価は NaN・-1 のまま、メタ情報は JSON 文字列）"},
    #   "処理": ["検査する", "配列とメタ情報を np.savez する"],
    #   "引数": {"path": "保存先"},
    #   "戻り値": [],
    #   "副作用": {"ファイルシステム": "npz を書く"}
    # }
    def save(self, path: Any) -> None:
        self.validate()
        meta = json.dumps({"format": DATASET_FORMAT, "game": self.game, "model_version": self.model_version, "sources": self.sources})
        np.savez(
            path, meta=np.array(meta), x=self.x, legal=self.legal, actual=self.actual, q=self.q, confidence=self.confidence,
            source=self.source, depth=self.depth, outcome=self.outcome, actual_value=self.actual_value,
        )

    # {
    #   "責務": {"load": "npz からデータセットを読む"},
    #   "処理": ["メタ情報の版を確かめる", "配列を戻して検査する"],
    #   "引数": {"path": "読み込む npz"},
    #   "戻り値": {"ds": "CounterfactualDataset"},
    #   "エラー": {"ValueError": "版が違う、または内容が不整合"}
    # }
    @staticmethod
    def load(path: Any) -> "CounterfactualDataset":
        data = np.load(path, allow_pickle=False)
        meta = json.loads(str(data["meta"]))
        if meta.get("format") != DATASET_FORMAT:
            raise ValueError(f"データセットの版が違います: {meta.get('format')}")
        ds = CounterfactualDataset(
            game=meta["game"], model_version=meta["model_version"], x=data["x"], legal=data["legal"], actual=data["actual"],
            q=data["q"], confidence=data["confidence"], source=data["source"], sources=list(meta["sources"]),
            depth=data["depth"], outcome=data["outcome"], actual_value=data["actual_value"],
        )
        ds.validate()
        return ds

    # {"責務": {"__len__": "行数を返す"}, "処理": [], "引数": {}, "戻り値": {"n": "行数"}}
    def __len__(self) -> int:
        return int(self.x.shape[0])


# {
#   "責務": {"instantaneous_regret": "実際の手に対する後悔 max(0, Q_alt - Q_chosen) を返す。比べる値が無ければ NaN"},
#   "処理": ["実際の手の値を、候補の評価値、無ければ actual_value から取る", "それが無い行は NaN", "評価済みの候補だけ差の正の部分を取る"],
#   "引数": {"ds": "データセット"},
#   "戻り値": {"regret": "(N, A)。未評価の候補・基準の値が無い行は NaN"},
#   "補足": ["実際の手自身の後悔は 0。基準を作れない行を 0 にしない（意味を捏造しない）"]
# }
def instantaneous_regret(ds: CounterfactualDataset) -> np.ndarray:
    n, _a = ds.q.shape
    rows = np.arange(n)
    base = np.full(n, np.nan, dtype=np.float64)
    has_actual = ds.actual >= 0
    base[has_actual] = ds.q[rows[has_actual], ds.actual[has_actual]]
    missing = np.isnan(base) & has_actual
    base[missing] = ds.actual_value[missing]
    regret = np.maximum(0.0, ds.q - base[:, None])
    regret[np.isnan(ds.q)] = np.nan
    regret[np.isnan(base), :] = np.nan
    return regret.astype(np.float32)


# {
#   "責務": {"LearnerConfig": "学習の設定を保持する"},
#   "フィールド": {
#     "mode": "imitation / outcome_imitation / regret_policy / q_regression", "steps": "更新回数", "batch": "ミニバッチの行数", "lr": "Adam の学習率",
#     "width": "ネットの幅", "depth": "残差ブロック数", "seed": "乱数の種", "prioritize": "後悔の大きい局面を多く引くか（後悔優先の再生）",
#     "priority_alpha": "優先度の指数（後悔^alpha + 一様の混合）", "temperature": "方策の温度（q_regression の softmax）"
#   },
#   "補足": ["既定値は暫定（Issue #309）。各モードで同じ steps・batch・lr・ネット構成にして同一計算量で比べる"]
# }
@dataclass(frozen=True)
class LearnerConfig:
    mode: str = "regret_policy"
    steps: int = 1500  # 暫定、Issue #309
    batch: int = 128  # 暫定、Issue #309
    lr: float = 2e-3  # 暫定、Issue #309
    width: int = 32  # 暫定、Issue #309
    depth: int = 2  # 暫定、Issue #309
    seed: int = 0
    prioritize: bool = False
    priority_alpha: float = 1.0  # 暫定、Issue #309
    temperature: float = 0.1  # 暫定、Issue #309


# {
#   "責務": {"regret_policy_target": "後悔の正の部分に比例する方策の目標（後悔マッチング）を作る"},
#   "処理": ["評価済み候補の後悔を取る", "正の和があれば比例配分", "全部 0 なら実際の手に確率 1（実際の手が最良だった）", "基準も実際の手も無い行は無効"],
#   "引数": {"ds": "データセット", "regret": "instantaneous_regret の結果"},
#   "戻り値": {"target": "(N, A)", "valid": "目標を作れた行の印 (N,)"}
# }
def regret_policy_target(ds: CounterfactualDataset, regret: np.ndarray) -> Tuple[np.ndarray, np.ndarray]:
    n, a = ds.q.shape
    r = np.nan_to_num(regret, nan=0.0)
    total = r.sum(axis=1)
    target = np.zeros((n, a), dtype=np.float32)
    positive = total > 1e-9
    target[positive] = r[positive] / total[positive, None]
    rows = np.arange(n)
    best_is_actual = ~positive & (ds.actual >= 0) & ~np.isnan(regret[rows, np.maximum(ds.actual, 0)])
    target[rows[best_is_actual], ds.actual[best_is_actual]] = 1.0
    valid = positive | best_is_actual
    return target, valid


# {
#   "責務": {"CounterfactualLearner": "反実仮想データから方策（または評価値）を学習し、合法手の確率を返す"},
#   "フィールド": {"config": "設定", "dim": "特徴量の次元", "actions": "行動数", "device": "learning_core のデバイス", "net": "ネット"}
# }
class CounterfactualLearner:
    # {"責務": {"__init__": "学習器を作る"}, "処理": ["モードを検査する", "デバイスを選ぶ"], "引数": {"config": "設定", "device": "None なら auto"}, "戻り値": [], "エラー": {"ValueError": "未知のモード"}}
    def __init__(self, config: LearnerConfig, device: Optional[Any] = None) -> None:
        if config.mode not in MODES:
            raise ValueError(f"モードは {MODES} のどれかです: {config.mode}")
        dev_mod, _budget, models = load_learning_core()
        self._models = models
        self.config = config
        self.device = device if device is not None else dev_mod.resolve_device("auto")
        self.torch = self.device.torch
        self.net: Any = None
        self.history: List[float] = []

    # {
    #   "責務": {"fit": "データセットで学習する"},
    #   "処理": [
    #     "検査する", "モードごとの目標と行の重みを作る（imitation は実際の手、outcome_imitation は勝った手を重く、regret_policy は後悔マッチング、q_regression は信頼度つきの評価値）",
    #     "prioritize なら後悔の最大値に比例して行を引く", "同じ steps・batch・lr で Adam 更新する"
    #   ],
    #   "引数": {"ds": "データセット"},
    #   "戻り値": {"loss": "最後の20更新の平均損失"},
    #   "エラー": {"ValueError": "学習できる行が無い"},
    #   "副作用": {"net": "作り直す"}
    # }
    def fit(self, ds: CounterfactualDataset) -> float:
        ds.validate()
        cfg = self.config
        torch = self.torch
        regret = instantaneous_regret(ds)
        n, a = ds.legal.shape
        rows = np.arange(n)
        weight = np.ones(n, dtype=np.float32)
        if cfg.mode == "imitation":
            valid = ds.actual >= 0
            target = np.zeros((n, a), dtype=np.float32)
            target[rows[valid], ds.actual[valid]] = 1.0
        elif cfg.mode == "outcome_imitation":
            # 実際の手を、その対局の結果（手番側の視点 -1〜1）で重み付けする。負けた手は学ばない
            valid = (ds.actual >= 0) & ~np.isnan(ds.outcome)
            target = np.zeros((n, a), dtype=np.float32)
            target[rows[valid], ds.actual[valid]] = 1.0
            weight = np.maximum(0.0, np.nan_to_num(ds.outcome, nan=0.0)).astype(np.float32)
            valid &= weight > 0
        elif cfg.mode == "regret_policy":
            target, valid = regret_policy_target(ds, regret)
        else:
            target = np.nan_to_num(ds.q, nan=0.0).astype(np.float32)
            weight = np.ones(n, dtype=np.float32)
            valid = (~np.isnan(ds.q)).sum(axis=1) > 0
        if not valid.any():
            raise ValueError("学習できる行がありません")
        idx_valid = np.flatnonzero(valid)
        probs = np.ones(len(idx_valid))
        if cfg.prioritize:
            r_max = np.nan_to_num(np.nanmax(np.where(np.isnan(regret), -1.0, regret), axis=1), nan=0.0).clip(min=0.0)
            probs = (1e-3 + r_max[idx_valid]) ** cfg.priority_alpha
        probs = probs * weight[idx_valid] if cfg.mode == "outcome_imitation" else probs
        probs = probs / probs.sum()

        torch.manual_seed(cfg.seed)
        spec = self._models.ModelSpec("residual_mlp", (1, 1, ds.x.shape[1]), a, width=cfg.width, depth=cfg.depth)
        self.net = self._models.build_model(spec).to(self.device.torch_device)
        self.net.train()
        opt = torch.optim.Adam(self.net.parameters(), lr=cfg.lr)
        gen = np.random.default_rng(cfg.seed)
        dev = self.device.torch_device
        x_all = torch.as_tensor(ds.x, device=dev)
        legal_all = torch.as_tensor(ds.legal.astype(np.float32), device=dev)
        target_all = torch.as_tensor(target, device=dev)
        conf_all = torch.as_tensor(np.where(np.isnan(ds.q), 0.0, ds.confidence), device=dev)
        known_all = torch.as_tensor((~np.isnan(ds.q)).astype(np.float32), device=dev)
        losses = []
        for _ in range(cfg.steps):
            # 重みは、行を引く確率に入れてある。損失側は一様平均にして、同一計算量を保つ
            pick = gen.choice(idx_valid, size=min(cfg.batch, len(idx_valid)), p=probs)
            ix = torch.as_tensor(pick, device=dev).long()
            logits, _v = self.net(x_all[ix])
            legal = legal_all[ix]
            if cfg.mode == "q_regression":
                mask = known_all[ix] * conf_all[ix]
                loss = (((logits - target_all[ix]) ** 2) * mask).sum() / mask.sum().clamp(min=1e-9)
            else:
                logp = torch.log_softmax(logits.masked_fill(legal == 0, -1e9), dim=1)
                loss = -(target_all[ix] * logp * legal).sum(dim=1).mean()
            opt.zero_grad()
            loss.backward()
            opt.step()
            losses.append(float(loss.detach().cpu()))
        self.history = losses
        return float(np.mean(losses[-20:]))

    # {
    #   "責務": {"policy": "局面の特徴と合法手から、合法手の確率を返す"},
    #   "処理": ["ネットの出力を取る", "q_regression は温度付き softmax、他は合法手での softmax", "非合法手は 0"],
    #   "引数": {"x": "(N, F)", "legal": "(N, A) の bool"},
    #   "戻り値": {"prob": "(N, A)"},
    #   "エラー": {"RuntimeError": "未学習"}
    # }
    def policy(self, x: np.ndarray, legal: np.ndarray) -> np.ndarray:
        if self.net is None:
            raise RuntimeError("未学習です（fit を先に呼ぶ）")
        torch = self.torch
        self.net.eval()
        with torch.no_grad():
            logits, _v = self.net(torch.as_tensor(x, device=self.device.torch_device))
        z = logits.float().cpu().numpy()
        if self.config.mode == "q_regression":
            z = z / self.config.temperature
        z = np.where(legal, z, -1e9)
        z = z - z.max(axis=1, keepdims=True)
        p = np.exp(z) * legal
        return p / p.sum(axis=1, keepdims=True)
