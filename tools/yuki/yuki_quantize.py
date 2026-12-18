#!/usr/bin/env python3
"""雪の村の死神ユキムラの教師混合と整数化（Issue #305 矛盾 01・08、完了条件「学習可能なNNUE系モデル」「CPU 推論」）。

設計: 学習は浮動小数で行い、保存の直前に整数へ量子化する（doc/ai/yuki/YUKIMURA_NNUE_V1.md §3）。
教師混合は整数の重み付き平均を、有理数で計算して四捨五入する（誤差の無い計算）。
"""

from __future__ import annotations

from dataclasses import dataclass, field
from fractions import Fraction

from yuki_nnue import INT16_MAX, INT16_MIN, Network, NnueError

# 教師の名前（yuki_train_entry.TEACHERS と同じ集合。循環の import を避けるためここに置く）。
TEACHER_NAMES = ("search_result", "game_result", "teacher_committee", "old_checkpoint")
# 教師の重みの上限（1 以上の整数。極端な重みによる桁あふれを防ぐ）。
MAX_TEACHER_WEIGHT = 1000


# {
#   "責務": {"MixError": "教師混合・量子化の入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"MixError": "重みが不正、教師値が欠けている、または量子化範囲を超えるときに送出される"}
# }
class MixError(Exception):
    pass


# {
#   "責務": {"round_half_away": "有理数を、0 から遠ざかる側に半分を四捨五入した整数にする"},
#   "処理": ["絶対値に 1/2 を足して床をとる", "符号を戻す"],
#   "引数": {"value": "丸める有理数"},
#   "戻り値": {"rounded": "四捨五入した整数"}
# }
def round_half_away(value: Fraction) -> int:
    magnitude = abs(value) + Fraction(1, 2)
    floored = magnitude.numerator // magnitude.denominator
    return floored if value >= 0 else -floored


# {
#   "責務": {"parse_mix": "教師混合の重み指定（name=重み,...）を辞書にする"},
#   "処理": ["カンマで分けて name=重み を読む", "名前が既知か検査する", "重みが 1〜MAX_TEACHER_WEIGHT の整数か検査する"],
#   "引数": {"text": "コマンドラインの重み指定（例: search_result=6,game_result=2）"},
#   "戻り値": {"weights": "教師名から整数の重みへの辞書（指定順）"},
#   "エラー": {"MixError": "形式が不正、未知の教師名、重みが範囲外、または重複があるとき"}
# }
def parse_mix(text: str) -> dict[str, int]:
    weights: dict[str, int] = {}
    for part in text.split(","):
        if "=" not in part:
            raise MixError(f"教師混合は name=重み で指定します: {part!r}")
        name, _, value = part.partition("=")
        name = name.strip()
        if name not in TEACHER_NAMES:
            raise MixError(f"未知の教師名です: {name}")
        if name in weights:
            raise MixError(f"教師名が重複しています: {name}")
        try:
            weight = int(value)
        except ValueError as error:
            raise MixError(f"重みは整数で指定します: {part!r}") from error
        if not (1 <= weight <= MAX_TEACHER_WEIGHT):
            raise MixError(f"重みは 1〜{MAX_TEACHER_WEIGHT} の整数です: {name}={weight}")
        weights[name] = weight
    if not weights:
        raise MixError("教師混合の重みが空です")
    return weights


# {
#   "責務": {"mix_target": "教師ごとの評価値を、整数の重み付き平均（四捨五入）で1つの target にする"},
#   "処理": ["重みの教師すべてに値があるか検査する", "重み付き和を有理数で求める", "重みの合計で割って四捨五入する"],
#   "引数": {"targets": "教師名から整数の評価値（cp）への辞書", "weights": "parse_mix の結果"},
#   "戻り値": {"target": "混合後の整数の評価値（cp）"},
#   "エラー": {"MixError": "重みのある教師の値が無い、または値が整数でないとき"}
# }
def mix_target(targets: dict[str, int], weights: dict[str, int]) -> int:
    total = 0
    weight_sum = 0
    for name, weight in weights.items():
        if name not in targets:
            raise MixError(f"教師 {name} の値がありません")
        value = targets[name]
        if type(value) is not int:
            raise MixError(f"教師 {name} の値が整数ではありません")
        total += weight * value
        weight_sum += weight
    if weight_sum < 1:
        raise MixError("教師の重みの合計が 0 です")
    return round_half_away(Fraction(total, weight_sum))


# {
#   "責務": {"quantize_int": "浮動小数の値を、倍率を掛けて四捨五入し、範囲内の整数にする"},
#   "処理": ["有理数として値に倍率を掛ける", "四捨五入する", "範囲外なら例外にする（黙って切り詰めない）"],
#   "引数": {"value": "量子化する浮動小数", "scale": "掛ける倍率", "low": "下限", "high": "上限", "name": "エラー表示用の項目名"},
#   "戻り値": {"quantized": "範囲内の整数"},
#   "エラー": {"MixError": "有限でない値、または範囲外になるとき"}
# }
def quantize_int(value: float, scale: int, low: int, high: int, name: str) -> int:
    if value != value or value in (float("inf"), float("-inf")):
        raise MixError(f"{name} が有限の値ではありません")
    quantized = round_half_away(Fraction(value) * scale)
    if not (low <= quantized <= high):
        raise MixError(f"{name} が量子化後の範囲 {low}〜{high} を超えました（{quantized}）")
    return quantized


# {
#   "責務": {"FloatNet": "学習中の浮動小数の NNUE（h = clip(特徴の和 + 隠れ層バイアス, 0, 1)、y = Σ 出力重み・h + 出力バイアス）を保持する"},
#   "処理": ["各配列の長さを保持する"],
#   "フィールド": {
#     "feature_count": "入力特徴の総数",
#     "hidden_size": "隠れ層の幅",
#     "feature_weights": "特徴ごとの重み（feature_count 行、各 hidden_size 個）",
#     "hidden_bias": "隠れ層のバイアス（hidden_size 個）",
#     "output_weights": "出力層の重み（hidden_size 個、単位は cp）",
#     "output_bias": "出力バイアス（cp）"
#   },
#   "副作用": "学習で書き換えられる可変の値",
#   "エラー": {"MixError": "配列の長さが hidden_size・feature_count と合わないとき"}
# }
@dataclass
class FloatNet:
    feature_count: int
    hidden_size: int
    feature_weights: list[list[float]]
    hidden_bias: list[float]
    output_weights: list[float]
    output_bias: float = 0.0
    qa: int = 127
    extra: dict = field(default_factory=dict)

    # {
    #   "責務": {"__post_init__": "配列の形を検査する"},
    #   "処理": ["行数と各行の長さを検査する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"},
    #   "エラー": {"MixError": "形が合わないとき"}
    # }
    def __post_init__(self) -> None:
        if len(self.feature_weights) != self.feature_count:
            raise MixError("feature_weights の行数が feature_count と一致しません")
        if any(len(row) != self.hidden_size for row in self.feature_weights):
            raise MixError("feature_weights の列数が hidden_size と一致しません")
        if len(self.hidden_bias) != self.hidden_size or len(self.output_weights) != self.hidden_size:
            raise MixError("hidden_bias・output_weights の長さが hidden_size と一致しません")

    # {
    #   "責務": {"predict": "有効な特徴の集合から、浮動小数の評価値（cp）を求める"},
    #   "処理": ["隠れ層の和を作る", "0〜1 に切り詰める", "出力層と内積を取る"],
    #   "引数": {"features": "有効な特徴番号の配列（重複不可）"},
    #   "戻り値": {"score": "評価値（cp、浮動小数）"},
    #   "エラー": {"MixError": "特徴番号が範囲外のとき"}
    # }
    def predict(self, features: list[int]) -> float:
        hidden = self._hidden(features)
        return sum(o * h for o, h in zip(self.output_weights, hidden)) + self.output_bias

    # {
    #   "責務": {"_hidden": "特徴から切り詰め前の隠れ層の値を求める（学習の勾配に使う）"},
    #   "処理": ["隠れ層のバイアスから始める", "有効な特徴の行を足す", "切り詰めは呼び出し側が行う"],
    #   "引数": {"features": "有効な特徴番号の配列"},
    #   "戻り値": {"pre": "切り詰め前の隠れ層の値"},
    #   "エラー": {"MixError": "特徴番号が範囲外のとき"}
    # }
    def _pre(self, features: list[int]) -> list[float]:
        pre = list(self.hidden_bias)
        for feature in features:
            if type(feature) is not int or not (0 <= feature < self.feature_count):
                raise MixError(f"特徴番号が範囲外です: {feature}")
            row = self.feature_weights[feature]
            pre = [p + w for p, w in zip(pre, row)]
        return pre

    # {
    #   "責務": {"_hidden": "特徴から 0〜1 に切り詰めた隠れ層の値を求める"},
    #   "処理": ["_pre で和を求める", "各要素を 0〜1 に切り詰める"],
    #   "引数": {"features": "有効な特徴番号の配列"},
    #   "戻り値": {"hidden": "切り詰め後の隠れ層の値"},
    #   "エラー": {"MixError": "特徴番号が範囲外のとき"}
    # }
    def _hidden(self, features: list[int]) -> list[float]:
        return [min(max(p, 0.0), 1.0) for p in self._pre(features)]


# {
#   "責務": {"quantize_network": "浮動小数の NNUE を、整数の Network（kadoka.yuki_nnue.v1）へ量子化する"},
#   "処理": ["特徴の重み・隠れ層バイアスを qa 倍して四捨五入する", "出力重みを四捨五入する（単位 cp）", "出力バイアスを qa 倍して四捨五入する", "Network の検査で範囲を確かめる"],
#   "引数": {"net": "学習後の FloatNet"},
#   "戻り値": {"network": "整数の Network。評価値は qa 倍の単位（score / qa が cp）"},
#   "エラー": {"MixError": "値が int16 の範囲を超えるとき", "NnueError": "Network の検査に失敗したとき"}
# }
def quantize_network(net: FloatNet) -> Network:
    qa = net.qa
    feature_weights = [
        [quantize_int(w, qa, INT16_MIN, INT16_MAX, "feature_weights") for w in row]
        for row in net.feature_weights
    ]
    feature_bias = [quantize_int(b, qa, INT16_MIN, INT16_MAX, "feature_bias") for b in net.hidden_bias]
    output_weights = [quantize_int(o, 1, INT16_MIN, INT16_MAX, "output_weights") for o in net.output_weights]
    output_bias = quantize_int(net.output_bias, qa, INT16_MIN, INT16_MAX, "output_bias")
    return Network(
        feature_count=net.feature_count,
        hidden_size=net.hidden_size,
        qa=qa,
        feature_weights=feature_weights,
        feature_bias=feature_bias,
        output_weights=output_weights,
        output_bias=output_bias,
    )


# {
#   "責務": {"quantization_error": "浮動小数の予測と整数 Network の予測の差（cp）を、局面の集合で測る"},
#   "処理": ["各局面で両方の評価値を求める", "整数の評価値を qa で割って cp にする", "差の最大と平均を求める"],
#   "引数": {"net": "FloatNet", "network": "量子化した Network", "samples": "特徴番号の配列の配列"},
#   "戻り値": {"max_abs": "差の絶対値の最大（cp）", "mean_abs": "差の絶対値の平均（cp）"},
#   "エラー": {"MixError": "局面が空のとき"}
# }
def quantization_error(net: FloatNet, network: Network, samples: list[list[int]]) -> dict:
    if not samples:
        raise MixError("量子化誤差を測る局面がありません")
    diffs = []
    for features in samples:
        exact = net.predict(features)
        integer = network.evaluate_features(features) / network.qa
        diffs.append(abs(exact - integer))
    return {"max_abs": max(diffs), "mean_abs": sum(diffs) / len(diffs)}
