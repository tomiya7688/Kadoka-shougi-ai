#!/usr/bin/env python3
"""結果分布（Value の分布）の汎用表現と、分布から危険度指標を取り出す共通 I/F。

値域は [-1, 1]（+1 が勝ち、0 が引き分け、-1 が負け）とする。
この モジュールは特定の AI に依存しない汎用部品で、真昼のほうき星だけでなく他の Preset からも使う。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Optional, Protocol

# 勝ちとみなす値の下限（値域の中点より上）。
WIN_THRESHOLD = 0.5  # 初期値。実測で決める（#308）
# 負けとみなす値の上限（値域の中点より下）。
LOSS_THRESHOLD = -0.5  # 初期値。実測で決める（#308）
# 分布の確率和の許容誤差。
PROBABILITY_SUM_TOLERANCE = 1e-9
# CVaR の既定の下側の質量（最悪 10% の平均）。
DEFAULT_CVAR_ALPHA = 0.1  # 初期値。実測で決める（#308）


class DistributionError(ValueError):
    pass


# {
#   "責務": {"ValueDistribution": "分布が共通で提供する指標の I/F を定める"},
#   "処理": ["平均・分散・分位点・CVaR・閾値を超える確率・反転を要求する"],
#   "補足": {"実装": "CategoricalDistribution と QuantileDistribution が実装する"}
# }
class ValueDistribution(Protocol):
    def mean(self) -> float: ...

    def variance(self) -> float: ...

    def quantile(self, q: float) -> float: ...

    def cvar(self, alpha: float) -> float: ...

    def prob_above(self, threshold: float) -> float: ...

    def prob_below(self, threshold: float) -> float: ...

    def entropy(self) -> Optional[float]: ...

    def flipped(self) -> "ValueDistribution": ...


# {
#   "責務": {"_check_finite": "数値が有限な実数か検査する"},
#   "処理": ["NaN と無限大を拒否する"],
#   "引数": {"value": "検査する値", "name": "エラー文に出す名前"},
#   "エラー": {"DistributionError": "有限でないとき送出される"}
# }
def _check_finite(value: float, name: str) -> None:
    if not isinstance(value, (int, float)) or not math.isfinite(value):
        raise DistributionError(f"{name} は有限の数で指定してください")


# {
#   "責務": {"_check_quantile_arg": "分位点の引数が 0 以上 1 以下か検査する"},
#   "処理": ["有限の数か検査する", "0 以上 1 以下か検査する"],
#   "引数": {"q": "分位点（0〜1）"},
#   "エラー": {"DistributionError": "範囲外・有限でない場合に送出される"}
# }
def _check_quantile_arg(q: float) -> None:
    _check_finite(q, "q")
    if not 0.0 <= q <= 1.0:
        raise DistributionError("q は 0 以上 1 以下で指定してください")


# {
#   "責務": {"CategoricalDistribution": "有限個の支持点と確率で結果分布を表す（W/D/L 相当を含む）"},
#   "処理": ["支持点が昇順で重複しないことを検査する", "確率が 0 以上で和が 1 であることを検査する"],
#   "フィールド": {"support": "支持点（値域内の昇順の数）", "probs": "各支持点の確率"},
#   "副作用": "なし（不変オブジェクト）",
#   "エラー": {"DistributionError": "支持点・確率の形式が不正なとき送出される"}
# }
@dataclass(frozen=True)
class CategoricalDistribution:
    support: tuple[float, ...]
    probs: tuple[float, ...]

    # {
    #   "責務": {"__post_init__": "支持点と確率の形式を検査する"},
    #   "処理": ["長さが一致し 1 以上か検査する", "支持点が有限で昇順かを検査する", "確率が 0 以上で和が 1 かを検査する"],
    #   "エラー": {"DistributionError": "形式が不正なとき送出される"}
    # }
    def __post_init__(self) -> None:
        if len(self.support) == 0 or len(self.support) != len(self.probs):
            raise DistributionError("support と probs は同じ長さで 1 以上必要です")
        for value in self.support:
            _check_finite(value, "support")
        for left, right in zip(self.support, self.support[1:]):
            if not left < right:
                raise DistributionError("support は重複なく昇順で指定してください")
        for prob in self.probs:
            _check_finite(prob, "probs")
            if prob < 0.0:
                raise DistributionError("probs は 0 以上で指定してください")
        if abs(sum(self.probs) - 1.0) > PROBABILITY_SUM_TOLERANCE:
            raise DistributionError("probs の和は 1 でなければなりません")

    # {
    #   "責務": {"mean": "分布の期待値を返す"},
    #   "処理": ["支持点と確率の内積を取る"],
    #   "戻り値": {"mean": "期待値（値域内の実数）"}
    # }
    def mean(self) -> float:
        return sum(value * prob for value, prob in zip(self.support, self.probs))

    # {
    #   "責務": {"variance": "分布の分散を返す"},
    #   "処理": ["期待値からの二乗偏差の期待値を取る"],
    #   "戻り値": {"variance": "分散（0 以上）"}
    # }
    def variance(self) -> float:
        center = self.mean()
        return max(0.0, sum(prob * (value - center) ** 2 for value, prob in zip(self.support, self.probs)))

    # {
    #   "責務": {"quantile": "累積確率が q 以上になる最小の支持点を返す"},
    #   "処理": ["累積確率を昇順に足す", "q を初めて超えた（以上になった）支持点を選ぶ"],
    #   "引数": {"q": "分位点（0〜1）"},
    #   "戻り値": {"value": "分位点の値"}
    # }
    def quantile(self, q: float) -> float:
        _check_quantile_arg(q)
        cumulative = 0.0
        for value, prob in zip(self.support, self.probs):
            cumulative += prob
            if cumulative >= q - PROBABILITY_SUM_TOLERANCE:
                return value
        return self.support[-1]

    # {
    #   "責務": {"cvar": "下側 alpha の質量の平均（最悪側の期待値）を返す"},
    #   "処理": ["値の小さい順に alpha の質量を取り出す", "取り出した値の加重平均を alpha で割る"],
    #   "引数": {"alpha": "下側の質量（0 より大きく 1 以下）"},
    #   "戻り値": {"cvar": "CVaR（値域内の実数）"},
    #   "エラー": {"DistributionError": "alpha が範囲外のとき送出される"}
    # }
    def cvar(self, alpha: float) -> float:
        _check_finite(alpha, "alpha")
        if not 0.0 < alpha <= 1.0:
            raise DistributionError("alpha は 0 より大きく 1 以下で指定してください")
        remaining = alpha
        total = 0.0
        for value, prob in zip(self.support, self.probs):
            take = min(prob, remaining)
            total += take * value
            remaining -= take
            if remaining <= PROBABILITY_SUM_TOLERANCE:
                break
        return total / alpha

    # {
    #   "責務": {"prob_above": "値が threshold を超える確率を返す"},
    #   "処理": ["threshold より大きい支持点の確率を足す"],
    #   "引数": {"threshold": "閾値"},
    #   "戻り値": {"prob": "確率（0〜1）"}
    # }
    def prob_above(self, threshold: float) -> float:
        _check_finite(threshold, "threshold")
        return sum(prob for value, prob in zip(self.support, self.probs) if value > threshold)

    # {
    #   "責務": {"prob_below": "値が threshold を下回る確率を返す"},
    #   "処理": ["threshold より小さい支持点の確率を足す"],
    #   "引数": {"threshold": "閾値"},
    #   "戻り値": {"prob": "確率（0〜1）"}
    # }
    def prob_below(self, threshold: float) -> float:
        _check_finite(threshold, "threshold")
        return sum(prob for value, prob in zip(self.support, self.probs) if value < threshold)

    # {
    #   "責務": {"entropy": "分布のエントロピー（nat）を返す"},
    #   "処理": ["確率 0 の項を除き -p log p を足す"],
    #   "戻り値": {"entropy": "エントロピー（0 以上）"}
    # }
    def entropy(self) -> Optional[float]:
        return max(0.0, -sum(prob * math.log(prob) for prob in self.probs if prob > 0.0))

    # {
    #   "責務": {"flipped": "手番が入れ替わった視点の分布を返す"},
    #   "処理": ["値の符号を反転し、昇順に並べ直す"],
    #   "戻り値": {"distribution": "反転した CategoricalDistribution"}
    # }
    def flipped(self) -> "CategoricalDistribution":
        pairs = sorted(zip((-value for value in self.support), self.probs))
        return CategoricalDistribution(tuple(value for value, _ in pairs), tuple(prob for _, prob in pairs))


# {
#   "責務": {"QuantileDistribution": "等確率の分位点の列（i+0.5 分位の値）で結果分布を表す"},
#   "処理": ["値が非減少で有限か検査する", "各分位点は等しい確率 1/n の代表値として扱う"],
#   "フィールド": {"values": "非減少の分位点の値（長さ 1 以上）"},
#   "補足": {"分位の位置": "i 番目（0 始まり）の値は水準 (i+0.5)/n に対応する"},
#   "副作用": "なし（不変オブジェクト）",
#   "エラー": {"DistributionError": "値が空・非有限・非減少のとき送出される"}
# }
@dataclass(frozen=True)
class QuantileDistribution:
    values: tuple[float, ...]

    # {
    #   "責務": {"__post_init__": "分位点の列が空でなく、有限で非減少かを検査する"},
    #   "処理": ["長さを検査する", "各値が有限か検査する", "隣り合う値が減っていないか検査する"],
    #   "エラー": {"DistributionError": "形式が不正なとき送出される"}
    # }
    def __post_init__(self) -> None:
        if len(self.values) == 0:
            raise DistributionError("values は 1 つ以上必要です")
        for value in self.values:
            _check_finite(value, "values")
        for left, right in zip(self.values, self.values[1:]):
            if right < left:
                raise DistributionError("values は非減少で指定してください")

    # {
    #   "責務": {"_level": "i 番目の分位点の水準を返す"},
    #   "処理": ["(i+0.5)/n を計算する"],
    #   "引数": {"index": "0 始まりの番号"},
    #   "戻り値": {"level": "水準（0〜1）"}
    # }
    def _level(self, index: int) -> float:
        return (index + 0.5) / len(self.values)

    # {
    #   "責務": {"mean": "分位点の平均を期待値の近似として返す"},
    #   "処理": ["等確率の代表値の平均を取る"],
    #   "戻り値": {"mean": "期待値の近似"}
    # }
    def mean(self) -> float:
        return sum(self.values) / len(self.values)

    # {
    #   "責務": {"variance": "分位点の標本分散を分散の近似として返す"},
    #   "処理": ["平均からの二乗偏差の平均を取る"],
    #   "戻り値": {"variance": "分散の近似（0 以上）"}
    # }
    def variance(self) -> float:
        center = self.mean()
        return sum((value - center) ** 2 for value in self.values) / len(self.values)

    # {
    #   "責務": {"quantile": "水準 q の分位点を区分線形補間で返す"},
    #   "処理": ["水準の位置を求める", "両端は最初・最後の値で固定する", "隣接する 2 点の間を線形補間する"],
    #   "引数": {"q": "分位点（0〜1）"},
    #   "戻り値": {"value": "分位点の値"}
    # }
    def quantile(self, q: float) -> float:
        _check_quantile_arg(q)
        count = len(self.values)
        position = q * count - 0.5
        if position <= 0.0:
            return self.values[0]
        if position >= count - 1:
            return self.values[-1]
        low = int(math.floor(position))
        weight = position - low
        return self.values[low] * (1.0 - weight) + self.values[low + 1] * weight

    # {
    #   "責務": {"cvar": "水準 alpha 以下の分位点の平均を CVaR の近似として返す"},
    #   "処理": ["水準が alpha 以下の代表値を集める", "1 つも無ければ最小の代表値を使う", "集めた値の平均を取る"],
    #   "引数": {"alpha": "下側の水準（0 より大きく 1 以下）"},
    #   "戻り値": {"cvar": "CVaR の近似"},
    #   "エラー": {"DistributionError": "alpha が範囲外のとき送出される"}
    # }
    def cvar(self, alpha: float) -> float:
        _check_finite(alpha, "alpha")
        if not 0.0 < alpha <= 1.0:
            raise DistributionError("alpha は 0 より大きく 1 以下で指定してください")
        tail = [value for index, value in enumerate(self.values) if self._level(index) <= alpha]
        if not tail:
            return self.values[0]
        return sum(tail) / len(tail)

    # {
    #   "責務": {"prob_above": "値が threshold を超える代表値の割合を返す"},
    #   "処理": ["threshold より大きい代表値を数え、総数で割る"],
    #   "引数": {"threshold": "閾値"},
    #   "戻り値": {"prob": "割合（0〜1）"}
    # }
    def prob_above(self, threshold: float) -> float:
        _check_finite(threshold, "threshold")
        return sum(1 for value in self.values if value > threshold) / len(self.values)

    # {
    #   "責務": {"prob_below": "値が threshold を下回る代表値の割合を返す"},
    #   "処理": ["threshold より小さい代表値を数え、総数で割る"],
    #   "引数": {"threshold": "閾値"},
    #   "戻り値": {"prob": "割合（0〜1）"}
    # }
    def prob_below(self, threshold: float) -> float:
        _check_finite(threshold, "threshold")
        return sum(1 for value in self.values if value < threshold) / len(self.values)

    # {
    #   "責務": {"entropy": "分位点表現ではエントロピーが定義されないため None を返す"},
    #   "処理": ["何もせず None を返す"],
    #   "戻り値": {"entropy": "None"}
    # }
    def entropy(self) -> Optional[float]:
        return None

    # {
    #   "責務": {"flipped": "手番が入れ替わった視点の分布を返す"},
    #   "処理": ["値の符号を反転し、非減少になるよう並べ直す"],
    #   "戻り値": {"distribution": "反転した QuantileDistribution"}
    # }
    def flipped(self) -> "QuantileDistribution":
        return QuantileDistribution(tuple(-value for value in reversed(self.values)))


# {
#   "責務": {"risk_metrics": "分布から共通の危険度指標を一式取り出す"},
#   "処理": [
#     "期待値・分散・エントロピーを求める",
#     "勝ち・負けの超過確率、下側確率、CVaR、下側と上側の分位点を求める",
#     "指標名をキーにした辞書へまとめる"
#   ],
#   "引数": {
#     "dist": "ValueDistribution を満たす分布",
#     "cvar_alpha": "CVaR の下側の質量"
#   },
#   "戻り値": {"metrics": "指標名から値への辞書（entropy は定義が無いとき None）"},
#   "補足": {
#     "expected_value": "期待値",
#     "win_probability": "値が WIN_THRESHOLD を超える確率",
#     "comeback_probability": "値が 0 を超える確率（負け局面から引き分け以上に戻る確率）",
#     "downside_probability": "値が 0 を下回る確率",
#     "tail_risk": "値が LOSS_THRESHOLD を下回る確率",
#     "variance": "分散（不確実性の一つ）",
#     "cvar": "下側 cvar_alpha の平均",
#     "lower_quantile": "0.1 分位点",
#     "upper_quantile": "0.9 分位点",
#     "entropy": "エントロピー（分位点表現は None）"
#   }
# }
def risk_metrics(dist: ValueDistribution, cvar_alpha: float = DEFAULT_CVAR_ALPHA) -> dict[str, Optional[float]]:
    return {
        "expected_value": dist.mean(),
        "win_probability": dist.prob_above(WIN_THRESHOLD),
        "comeback_probability": dist.prob_above(0.0),
        "downside_probability": dist.prob_below(0.0),
        "tail_risk": dist.prob_below(LOSS_THRESHOLD),
        "variance": dist.variance(),
        "cvar": dist.cvar(cvar_alpha),
        "lower_quantile": dist.quantile(0.1),
        "upper_quantile": dist.quantile(0.9),
        "entropy": dist.entropy(),
    }
