"""結果分布（categorical と quantile）を線形モデルで学習する numpy 実装。

真昼のほうき星（#308）の Distributional Value の学習器。NN ではなく、特徴量の線形写像を
2 種類の出力（カテゴリ分布・分位点）へつなぐ最小の学習器である。
学習は Adam と全局面の勾配で行い、乱数は seed で固定する（同じ入力なら同じ重みになる）。
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any, Optional

import numpy as np

import native_kernel

# カテゴリ分布の支持点の数（値域 [-1, 1] を等間隔に分ける。#308 の既定値）
SUPPORT_SIZE = 9  # 初期値。実測で決める（#308）
SUPPORT = np.linspace(-1.0, 1.0, SUPPORT_SIZE)
# 分位点の数と水準（(i+0.5)/n。QuantileDistribution と同じ定義。#308 の既定値は 9 分位）
QUANTILE_COUNT = 9  # 初期値。実測で決める（#308）
QUANTILE_LEVELS = (np.arange(QUANTILE_COUNT) + 0.5) / QUANTILE_COUNT
# 学習の既定値（#308 に値が無いため、初期値として置く）
DEFAULT_EPOCHS = 400  # 初期値。実測で決める（#308）
DEFAULT_LEARNING_RATE = 0.02  # 初期値。実測で決める（#308）
DEFAULT_L2 = 1e-4  # 初期値。実測で決める（#308）
DEFAULT_SEED = 308
# 重みの版の表記（予測の版。校正の版とは別に管理する）
MODEL_VERSION_PREFIX = "distvalue-linear-v1"
# 数値の下限・上限（log の発散を防ぐ）
EPS = 1e-12


class LearnerError(ValueError):
    """学習データの形式や設定が不正な時に送出される例外。"""


# {
#   "責務": {"DistValueModel": "特徴量から、カテゴリ分布と分位点を出す線形モデルの重みを保持する"},
#   "処理": ["特徴量を標準化する", "カテゴリ分布は線形写像の softmax で出す", "分位点は線形写像の値をそのまま出し、推論時に昇順へ並べる"],
#   "フィールド": {
#     "mean・scale": "標準化に使う平均と標準偏差（学習データから求める）",
#     "w_cat・b_cat": "カテゴリ分布の重みと切片",
#     "w_q・b_q": "分位点の重みと切片",
#     "seed": "初期化の乱数種",
#     "data_sha256": "学習に使った局の記録の SHA-256（版の追跡用）"
#   },
#   "副作用": "fit は重みを変える",
#   "エラー": {"LearnerError": "入力の形や値が不正な時に送出される"}
# }
class DistValueModel:
    def __init__(self, feature_dim: int, seed: int = DEFAULT_SEED) -> None:
        if feature_dim < 1:
            raise LearnerError("特徴量の次元は 1 以上である必要があります")
        rng = np.random.default_rng(seed)
        self.feature_dim = feature_dim
        self.seed = seed
        self.mean = np.zeros(feature_dim)
        self.scale = np.ones(feature_dim)
        self.w_cat = rng.normal(0.0, 0.01, size=(SUPPORT_SIZE, feature_dim))
        self.b_cat = np.zeros(SUPPORT_SIZE)
        self.w_q = rng.normal(0.0, 0.01, size=(QUANTILE_COUNT, feature_dim))
        self.b_q = np.linspace(-0.5, 0.5, QUANTILE_COUNT)
        self.data_sha256: Optional[str] = None

    # {
    #   "責務": {"_standardize": "特徴量を学習時の平均と標準偏差で標準化する"},
    #   "処理": ["平均を引き、標準偏差で割る"],
    #   "引数": {"x": "特徴量の行列（局面 × 次元）"},
    #   "戻り値": {"z": "標準化した行列"}
    # }
    def _standardize(self, x: np.ndarray) -> np.ndarray:
        return (x - self.mean) / self.scale

    # {
    #   "責務": {"fit": "学習データで重みを求める（カテゴリ分布は交差エントロピー、分位点は pinball 損失）"},
    #   "処理": ["標準化の統計量を学習データから求める", "目標値を支持点へ線形に配分し、交差エントロピーで重みを更新する", "各水準の pinball 損失の勾配で分位点の重みを更新する", "Adam で epochs 回更新する"],
    #   "引数": {
    #     "x": "学習の特徴量（局面 × 次元）",
    #     "y": "目標値（-1 から 1 の値、手番側視点）",
    #     "epochs": "更新回数",
    #     "learning_rate": "学習率",
    #     "l2": "重み減衰の係数"
    #   },
    #   "戻り値": {"history": "epoch ごとの損失（カテゴリ交差エントロピーと分位点 pinball の和）の列"},
    #   "副作用": "重みと標準化の統計量を変える",
    #   "エラー": {"LearnerError": "形や値が不正、または有限でない時に送出される"}
    # }
    def fit(self, x: np.ndarray, y: np.ndarray, epochs: int = DEFAULT_EPOCHS, learning_rate: float = DEFAULT_LEARNING_RATE, l2: float = DEFAULT_L2) -> list[float]:
        x = np.asarray(x, dtype=np.float64)
        y = np.asarray(y, dtype=np.float64)
        if x.ndim != 2 or x.shape[1] != self.feature_dim or x.shape[0] == 0:
            raise LearnerError("特徴量は 1 行以上、列数 feature_dim の行列である必要があります")
        if y.shape != (x.shape[0],) or not np.all(np.isfinite(y)) or np.any(np.abs(y) > 1.0 + EPS):
            raise LearnerError("目標値は局面数と同じ長さで、-1 から 1 の有限な数である必要があります")
        if epochs < 1 or learning_rate <= 0.0 or l2 < 0.0:
            raise LearnerError("epochs は 1 以上、learning_rate は正、l2 は 0 以上である必要があります")
        self.mean = x.mean(axis=0)
        scale = x.std(axis=0)
        self.scale = np.where(scale < EPS, 1.0, scale)
        z = self._standardize(x)
        target = _two_hot(y)
        n = z.shape[0]
        taus = QUANTILE_LEVELS[None, :]
        params = ["w_cat", "b_cat", "w_q", "b_q"]
        moment1 = {p: np.zeros_like(getattr(self, p)) for p in params}
        moment2 = {p: np.zeros_like(getattr(self, p)) for p in params}
        beta1, beta2, adam_eps = 0.9, 0.999, 1e-8
        history: list[float] = []
        for step in range(1, epochs + 1):
            logits = z @ self.w_cat.T + self.b_cat
            probs = _softmax(logits)
            ce = -np.sum(target * np.log(probs + EPS)) / n
            grad_logits = (probs - target) / n
            g = {
                "w_cat": grad_logits.T @ z + l2 * self.w_cat,
                "b_cat": grad_logits.sum(axis=0),
            }
            preds = z @ self.w_q.T + self.b_q
            err = y[:, None] - preds
            pinball = np.mean(np.maximum(taus * err, (taus - 1.0) * err))
            # pinball の勾配: 予測が目標より大きい（err < 0）なら (1 - tau)、小さいなら -tau
            grad_preds = np.where(err > 0, -taus, 1.0 - taus) / n
            g["w_q"] = grad_preds.T @ z + l2 * self.w_q
            g["b_q"] = grad_preds.sum(axis=0)
            history.append(float(ce + pinball))
            for p in params:
                moment1[p] = beta1 * moment1[p] + (1 - beta1) * g[p]
                moment2[p] = beta2 * moment2[p] + (1 - beta2) * g[p] ** 2
                m_hat = moment1[p] / (1 - beta1 ** step)
                v_hat = moment2[p] / (1 - beta2 ** step)
                setattr(self, p, getattr(self, p) - learning_rate * m_hat / (np.sqrt(v_hat) + adam_eps))
        if not np.all(np.isfinite(self.w_cat)) or not np.all(np.isfinite(self.w_q)):
            raise LearnerError("学習が発散しました（学習率を下げてください）")
        return history

    # {
    #   "責務": {"predict_probs": "特徴量から、各局面のカテゴリ分布の確率（支持点ごと）を出す"},
    #   "処理": ["標準化する", "線形写像と softmax で確率を出す"],
    #   "引数": {"x": "特徴量の行列（局面 × 次元）"},
    #   "戻り値": {"probs": "局面 × 支持点の確率行列（各行の和は 1）"}
    # }
    def predict_probs(self, x: np.ndarray) -> np.ndarray:
        x = np.asarray(x, dtype=np.float64)
        # AVX2 の SIMD カーネルが使えれば、それで推論する（D-54）。無ければ numpy。
        lib = native_kernel.load_kernel()
        if lib is not None:
            return native_kernel.predict_probs_native(lib, x, self.mean, self.scale, self.w_cat, self.b_cat)
        return self.predict_probs_numpy(x)

    # {
    #   "責務": {"predict_probs_numpy": "numpy だけでカテゴリ分布の確率を出す（SIMD カーネルとの照合の基準）"},
    #   "引数": {"x": "特徴量の行列（局面 × 次元）"},
    #   "戻り値": {"probs": "局面 × 支持点の確率行列"}
    # }
    def predict_probs_numpy(self, x: np.ndarray) -> np.ndarray:
        x = np.asarray(x, dtype=np.float64)
        return _softmax(self._standardize(x) @ self.w_cat.T + self.b_cat)

    # {
    #   "責務": {"predict_quantiles": "特徴量から、各局面の分位点を昇順で出す"},
    #   "処理": ["標準化する", "線形写像の値を出す", "各行を昇順に並べて分位点の交差を防ぐ"],
    #   "引数": {"x": "特徴量の行列（局面 × 次元）"},
    #   "戻り値": {"quantiles": "局面 × 分位点の行列（各行は非減少）"}
    # }
    def predict_quantiles(self, x: np.ndarray) -> np.ndarray:
        x = np.asarray(x, dtype=np.float64)
        return np.sort(self._standardize(x) @ self.w_q.T + self.b_q, axis=1)

    # {
    #   "責務": {"win_probability": "カテゴリ分布から、勝ち（値 0.5 超）と引き分けの半分を足した期待勝率を出す"},
    #   "処理": ["値が 0.5 を超える支持点の確率を足す", "値が 0 の支持点の確率の半分を足す"],
    #   "引数": {"probs": "局面 × 支持点の確率行列"},
    #   "戻り値": {"win": "局面ごとの期待勝率（0 以上 1 以下）"}
    # }
    @staticmethod
    def win_probability(probs: np.ndarray) -> np.ndarray:
        win = probs[:, SUPPORT > 0.5].sum(axis=1) + 0.5 * probs[:, np.isclose(SUPPORT, 0.0)].sum(axis=1)
        return np.clip(win, 0.0, 1.0)

    # {
    #   "責務": {"to_record": "重みと版の情報を JSON に書ける辞書にする"},
    #   "処理": ["配列を数値のリストにする", "学習データの SHA-256 と乱数種を含める"],
    #   "戻り値": {"record": "チェックポイントの辞書"}
    # }
    def to_record(self) -> dict[str, Any]:
        return {
            "feature_dim": self.feature_dim,
            "seed": self.seed,
            "data_sha256": self.data_sha256,
            "mean": self.mean.tolist(),
            "scale": self.scale.tolist(),
            "w_cat": self.w_cat.tolist(),
            "b_cat": self.b_cat.tolist(),
            "w_q": self.w_q.tolist(),
            "b_q": self.b_q.tolist(),
            "support": SUPPORT.tolist(),
            "quantile_levels": QUANTILE_LEVELS.tolist(),
        }

    # {
    #   "責務": {"from_record": "to_record の辞書から重みを復元する"},
    #   "処理": ["次元と配列の形を検査する", "配列を numpy にして各フィールドへ入れる"],
    #   "引数": {"record": "チェックポイントの辞書"},
    #   "戻り値": {"model": "復元したモデル"},
    #   "エラー": {"LearnerError": "形が合わない時に送出される"}
    # }
    @classmethod
    def from_record(cls, record: dict[str, Any]) -> "DistValueModel":
        model = cls(int(record["feature_dim"]), int(record["seed"]))
        model.data_sha256 = record.get("data_sha256")
        model.mean = np.asarray(record["mean"], dtype=np.float64)
        model.scale = np.asarray(record["scale"], dtype=np.float64)
        model.w_cat = np.asarray(record["w_cat"], dtype=np.float64)
        model.b_cat = np.asarray(record["b_cat"], dtype=np.float64)
        model.w_q = np.asarray(record["w_q"], dtype=np.float64)
        model.b_q = np.asarray(record["b_q"], dtype=np.float64)
        if model.w_cat.shape != (SUPPORT_SIZE, model.feature_dim) or model.w_q.shape != (QUANTILE_COUNT, model.feature_dim):
            raise LearnerError("チェックポイントの重みの形が合いません")
        return model

    # {
    #   "責務": {"parameter_count": "学習する数値（重みと切片）の総数を返す"},
    #   "処理": ["各配列の要素数を足す"],
    #   "戻り値": {"count": "数値の総数"}
    # }
    def parameter_count(self) -> int:
        return int(self.w_cat.size + self.b_cat.size + self.w_q.size + self.b_q.size)


# {
#   "責務": {"_softmax": "行ごとの softmax を数値的に安定に計算する"},
#   "処理": ["行の最大値を引いてから指数を取る", "行の和で割る"],
#   "引数": {"logits": "ロジットの行列"},
#   "戻り値": {"probs": "確率の行列"}
# }
def _softmax(logits: np.ndarray) -> np.ndarray:
    shifted = logits - logits.max(axis=1, keepdims=True)
    expo = np.exp(shifted)
    return expo / expo.sum(axis=1, keepdims=True)


# {
#   "責務": {"_two_hot": "目標値を、両隣の支持点へ線形に配分した確率の行列にする"},
#   "処理": ["各目標値について、挟む 2 つの支持点を求める", "距離に応じて重みを 2 点へ割り振る"],
#   "引数": {"y": "目標値の列（-1 から 1）"},
#   "戻り値": {"target": "目標値 × 支持点の行列（各行の和は 1）"},
#   "補足": ["値が支持点と一致する時は、その支持点へ全部を配分する"]
# }
def _two_hot(y: np.ndarray) -> np.ndarray:
    pos = (np.clip(y, -1.0, 1.0) + 1.0) / 2.0 * (SUPPORT_SIZE - 1)
    lower = np.clip(np.floor(pos).astype(int), 0, SUPPORT_SIZE - 1)
    upper = np.clip(lower + 1, 0, SUPPORT_SIZE - 1)
    frac = pos - lower
    target = np.zeros((y.shape[0], SUPPORT_SIZE))
    rows = np.arange(y.shape[0])
    np.add.at(target, (rows, lower), 1.0 - frac)
    np.add.at(target, (rows, upper), frac)
    return target


# {
#   "責務": {"data_digest": "局の記録ファイルの SHA-256 を返す（版の追跡用）"},
#   "処理": ["ファイルを読み、SHA-256 の 16 進文字列にする"],
#   "引数": {"path": "局の記録ファイルのパス"},
#   "戻り値": {"digest": "SHA-256 の 16 進文字列"}
# }
def data_digest(path: Path) -> str:
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


# {
#   "責務": {"version_for": "学習データの SHA-256 から、予測の版の名前を作る"},
#   "処理": ["MODEL_VERSION_PREFIX に SHA-256 の先頭 12 文字を付ける"],
#   "引数": {"digest": "学習データの SHA-256"},
#   "戻り値": {"version": "予測の版の名前"}
# }
def version_for(digest: str) -> str:
    return f"{MODEL_VERSION_PREFIX}-{digest[:12]}"


# {
#   "責務": {"save_checkpoint": "モデルの重みと版の情報を JSON で保存する"},
#   "処理": ["版の名前と学習データの SHA-256 を含める", "JSON として書く"],
#   "引数": {"model": "学習済みモデル", "path": "保存先", "extra": "追加で書く情報（評価結果など）"},
#   "戻り値": {"record": "保存した辞書"}
# }
def save_checkpoint(model: DistValueModel, path: Path, extra: Optional[dict[str, Any]] = None) -> dict[str, Any]:
    record = model.to_record()
    record["model_version"] = version_for(model.data_sha256 or "none")
    if extra:
        record["extra"] = extra
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    Path(path).write_text(json.dumps(record, ensure_ascii=False, indent=1), encoding="utf-8")
    return record


# {
#   "責務": {"load_checkpoint": "保存した JSON から、モデルと版の名前を読む"},
#   "処理": ["JSON を読む", "重みを復元する"],
#   "引数": {"path": "チェックポイントのパス"},
#   "戻り値": {"model": "復元したモデル", "record": "読んだ辞書全体"},
#   "エラー": {"LearnerError": "形が合わない時に送出される"}
# }
def load_checkpoint(path: Path) -> tuple[DistValueModel, dict[str, Any]]:
    record = json.loads(Path(path).read_text(encoding="utf-8"))
    return DistValueModel.from_record(record), record
