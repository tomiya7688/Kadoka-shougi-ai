#!/usr/bin/env python3
"""雪の村の死神ユキムラの NNUE 評価を、整数だけで CPU 上に計算する参照実装（Issue #305 完了条件「CPU 推論」「incremental update」）。"""

from __future__ import annotations

import json
from pathlib import Path

FORMAT = "kadoka.yuki_nnue.v1"
INT16_MIN = -32768
INT16_MAX = 32767
INT32_MIN = -(2**31)
INT32_MAX = 2**31 - 1
# 入力特徴の集合（盤面・持駒・手番・玉位置の表し方）は未確定のため、この関数は特徴の番号だけを受け取る（#305 本文の矛盾 02。特徴抽出は未実装）。


# {
#   "責務": {"NnueError": "NNUE の重みの不備、特徴の不正、差分更新の不整合を利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"NnueError": "重みの読込・検査に失敗したとき、特徴が範囲外・重複・未登録のとき送出される"}
# }
class NnueError(Exception):
    pass


# {
#   "責務": {"_is_int": "値が真偽値を除く整数か判定する"},
#   "処理": ["bool を整数として扱わない", "int 型か判定する"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"is_int": "整数なら True"}
# }
def _is_int(value: object) -> bool:
    return type(value) is int


# {
#   "責務": {"_check_int_list": "整数の配列が期待する長さと範囲を満たすか検査する"},
#   "処理": ["配列であるか検査する", "長さを検査する", "各要素が整数で範囲内か検査する"],
#   "引数": {"name": "エラー表示用の項目名", "values": "検査する値", "length": "必要な長さ", "low": "下限", "high": "上限"},
#   "戻り値": {"values": "検査済みの配列"},
#   "エラー": {"NnueError": "配列でない、長さが違う、または範囲外の要素があるとき"}
# }
def _check_int_list(name: str, values: object, length: int, low: int, high: int) -> list[int]:
    if not isinstance(values, list):
        raise NnueError(f"{name} が配列ではありません")
    if len(values) != length:
        raise NnueError(f"{name} の長さが {length} ではありません（{len(values)}）")
    for index, value in enumerate(values):
        if not _is_int(value) or not (low <= value <= high):
            raise NnueError(f"{name} の {index} 番目が {low}〜{high} の整数ではありません")
    return list(values)


# {
#   "責務": {"Network": "整数の NNUE 重みを保持し、検査済みの形と範囲で固定する"},
#   "処理": ["各配列の長さと範囲を検査する", "重みを保持する"],
#   "フィールド": {
#     "feature_count": "入力特徴の総数（#305 の特徴集合の大きさ）",
#     "hidden_size": "隠れ層の幅",
#     "qa": "clipped ReLU の上限（1 以上の整数）",
#     "feature_weights": "特徴ごとの重みの行（feature_count 行、各 hidden_size 個）",
#     "feature_bias": "隠れ層のバイアス（hidden_size 個）",
#     "output_weights": "出力層の重み（hidden_size 個）",
#     "output_bias": "出力層のバイアス"
#   },
#   "副作用": "なし（読み取り専用の値として保持する）",
#   "エラー": {"NnueError": "形・範囲・整数型のいずれかが不正なとき"}
# }
class Network:
    def __init__(
        self,
        *,
        feature_count: int,
        hidden_size: int,
        qa: int,
        feature_weights: list[list[int]],
        feature_bias: list[int],
        output_weights: list[int],
        output_bias: int,
    ) -> None:
        if not _is_int(feature_count) or feature_count < 1:
            raise NnueError("feature_count は 1 以上の整数です")
        if not _is_int(hidden_size) or hidden_size < 1:
            raise NnueError("hidden_size は 1 以上の整数です")
        if not _is_int(qa) or not (1 <= qa <= INT16_MAX):
            raise NnueError("qa は 1〜32767 の整数です")
        if not isinstance(feature_weights, list) or len(feature_weights) != feature_count:
            raise NnueError(f"feature_weights の行数が feature_count（{feature_count}）と一致しません")
        self.feature_count = feature_count
        self.hidden_size = hidden_size
        self.qa = qa
        self.feature_weights = [
            _check_int_list(f"feature_weights[{row}]", feature_weights[row], hidden_size, INT16_MIN, INT16_MAX)
            for row in range(feature_count)
        ]
        self.feature_bias = _check_int_list("feature_bias", feature_bias, hidden_size, INT16_MIN, INT16_MAX)
        self.output_weights = _check_int_list("output_weights", output_weights, hidden_size, INT16_MIN, INT16_MAX)
        # 出力バイアスは qa 倍の単位（score と同じ）で持つので、int16 に収まらないことがある。int32 で持つ（#305）。
        if not _is_int(output_bias) or not (INT32_MIN <= output_bias <= INT32_MAX):
            raise NnueError("output_bias は int32 の範囲の整数です")
        self.output_bias = output_bias

    # {
    #   "責務": {"parameter_count": "重みとバイアスの総数を返す（学習の入口の計画に使う）"},
    #   "処理": ["特徴の重み・隠れ層バイアス・出力重み・出力バイアスの数を足す"],
    #   "引数": {},
    #   "戻り値": {"count": "パラメータの総数"}
    # }
    def parameter_count(self) -> int:
        return self.feature_count * self.hidden_size + 2 * self.hidden_size + 1

    # {
    #   "責務": {"evaluate_features": "特徴の集合から評価値を全再計算する（差分更新の照合用の基準）"},
    #   "処理": ["Accumulator を特徴で初期化する", "評価を計算する"],
    #   "引数": {"features": "有効な特徴番号の配列（重複不可）"},
    #   "戻り値": {"score": "整数の評価値"},
    #   "エラー": {"NnueError": "特徴が範囲外または重複のとき"}
    # }
    def evaluate_features(self, features: list[int]) -> int:
        accumulator = Accumulator(self)
        accumulator.refresh(features)
        return accumulator.evaluate()


# {
#   "責務": {"Accumulator": "有効な特徴の集合に対応する隠れ層の和を保持し、差分で更新する"},
#   "処理": ["特徴の追加は該当行を足し、削除は引く", "評価は隠れ層の clipped ReLU と出力層の内積で行う"],
#   "フィールド": {"_net": "重みの持ち主", "_values": "隠れ層の和（整数）", "_active": "有効な特徴の集合"},
#   "副作用": "評価値の状態を更新する（refresh・add・remove）",
#   "エラー": {"NnueError": "範囲外の特徴、有効でない特徴の削除、有効な特徴の二重追加のとき"}
# }
class Accumulator:
    def __init__(self, network: Network) -> None:
        self._net = network
        self._values = list(network.feature_bias)
        self._active: set[int] = set()

    # {
    #   "責務": {"refresh": "特徴の集合から累積和を作り直す（玉移動など差分にしない更新）"},
    #   "処理": ["バイアスに戻す", "各特徴を add で加える"],
    #   "引数": {"features": "有効な特徴番号の配列（重複不可）"},
    #   "戻り値": {"none": "なし"},
    #   "副作用": "累積和と有効な特徴の集合を置き換える",
    #   "エラー": {"NnueError": "範囲外または重複の特徴があるとき"}
    # }
    def refresh(self, features: list[int]) -> None:
        self._values = list(self._net.feature_bias)
        self._active = set()
        for feature in features:
            self.add(feature)

    # {
    #   "責務": {"add": "1つの特徴を有効にして、その行を累積和に足す"},
    #   "処理": ["範囲と重複を検査する", "隠れ層の各要素に重みを足す"],
    #   "引数": {"feature": "追加する特徴番号"},
    #   "戻り値": {"none": "なし"},
    #   "副作用": "累積和と有効な特徴の集合を更新する",
    #   "エラー": {"NnueError": "範囲外の特徴、または既に有効な特徴のとき"}
    # }
    def add(self, feature: int) -> None:
        self._check_feature(feature)
        if feature in self._active:
            raise NnueError(f"特徴 {feature} は既に有効です")
        row = self._net.feature_weights[feature]
        self._values = [v + w for v, w in zip(self._values, row)]
        self._active.add(feature)

    # {
    #   "責務": {"remove": "有効な1つの特徴を無効にして、その行を累積和から引く"},
    #   "処理": ["範囲と有効かを検査する", "隠れ層の各要素から重みを引く"],
    #   "引数": {"feature": "削除する特徴番号"},
    #   "戻り値": {"none": "なし"},
    #   "副作用": "累積和と有効な特徴の集合を更新する",
    #   "エラー": {"NnueError": "範囲外の特徴、または有効でない特徴のとき"}
    # }
    def remove(self, feature: int) -> None:
        self._check_feature(feature)
        if feature not in self._active:
            raise NnueError(f"特徴 {feature} は有効ではありません")
        row = self._net.feature_weights[feature]
        self._values = [v - w for v, w in zip(self._values, row)]
        self._active.remove(feature)

    # {
    #   "責務": {"evaluate": "現在の累積和から整数の評価値を計算する"},
    #   "処理": ["隠れ層の値を 0〜qa に切り詰める", "出力層の重みとの内積にバイアスを足す"],
    #   "引数": {},
    #   "戻り値": {"score": "整数の評価値"}
    # }
    def evaluate(self) -> int:
        qa = self._net.qa
        total = self._net.output_bias
        for value, weight in zip(self._values, self._net.output_weights):
            activated = min(max(value, 0), qa)
            total += weight * activated
        return total

    # {
    #   "責務": {"active_features": "現在有効な特徴番号を昇順で返す（照合や記録に使う）"},
    #   "処理": ["集合を昇順の配列にする"],
    #   "引数": {},
    #   "戻り値": {"features": "有効な特徴番号の昇順配列"}
    # }
    def active_features(self) -> list[int]:
        return sorted(self._active)

    # {
    #   "責務": {"_check_feature": "特徴番号が 0 以上 feature_count 未満の整数か検査する"},
    #   "処理": ["整数か検査する", "範囲を検査する"],
    #   "引数": {"feature": "検査する特徴番号"},
    #   "戻り値": {"none": "なし"},
    #   "エラー": {"NnueError": "整数でない、または範囲外のとき"}
    # }
    def _check_feature(self, feature: int) -> None:
        if not _is_int(feature) or not (0 <= feature < self._net.feature_count):
            raise NnueError(f"特徴番号 {feature} は 0〜{self._net.feature_count - 1} の整数ではありません")


# {
#   "責務": {"network_from_dict": "JSON の辞書から Network を作り、形式名を検査する"},
#   "処理": ["format が kadoka.yuki_nnue.v1 か検査する", "各項目を Network に渡す"],
#   "引数": {"data": "読み込んだ JSON の辞書"},
#   "戻り値": {"network": "検査済みの Network"},
#   "エラー": {"NnueError": "format が違う、項目が足りない、または値が不正なとき"}
# }
def network_from_dict(data: object) -> Network:
    if not isinstance(data, dict):
        raise NnueError("重みファイルがオブジェクトではありません")
    if data.get("format") != FORMAT:
        raise NnueError(f"format が {FORMAT} ではありません")
    keys = ("feature_count", "hidden_size", "qa", "feature_weights", "feature_bias", "output_weights", "output_bias")
    missing = [key for key in keys if key not in data]
    if missing:
        raise NnueError(f"重みファイルに項目がありません: {', '.join(missing)}")
    return Network(**{key: data[key] for key in keys})


# {
#   "責務": {"network_to_dict": "Network を保存用の JSON 辞書へ変換する"},
#   "処理": ["format と各項目を並べる"],
#   "引数": {"network": "変換する Network"},
#   "戻り値": {"data": "JSON へ書ける辞書"}
# }
def network_to_dict(network: Network) -> dict:
    return {
        "format": FORMAT,
        "feature_count": network.feature_count,
        "hidden_size": network.hidden_size,
        "qa": network.qa,
        "feature_weights": network.feature_weights,
        "feature_bias": network.feature_bias,
        "output_weights": network.output_weights,
        "output_bias": network.output_bias,
    }


# {
#   "責務": {"load_network": "重みファイル（kadoka.yuki_nnue.v1）を読み、検査済みの Network を返す"},
#   "処理": ["ファイルを JSON として読む", "network_from_dict で検査する"],
#   "引数": {"path": "重みファイルのパス"},
#   "戻り値": {"network": "検査済みの Network"},
#   "エラー": {"NnueError": "読めない、JSON でない、または検査に失敗したとき"}
# }
def load_network(path: Path) -> Network:
    try:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, json.JSONDecodeError) as error:
        raise NnueError(f"重みファイルを読めません: {path} ({error})") from error
    return network_from_dict(data)


# {
#   "責務": {"save_network": "Network を重みファイルとして書き出す（既存ファイルは上書きしない）"},
#   "処理": ["出力先が無いか確認する", "JSON として書く"],
#   "引数": {"network": "書き出す Network", "path": "出力先のパス"},
#   "戻り値": {"none": "なし"},
#   "副作用": "path にファイルを作る",
#   "エラー": {"NnueError": "出力先が既に存在するとき"}
# }
def save_network(network: Network, path: Path) -> None:
    if path.exists():
        raise NnueError(f"出力先が既に存在します（上書きしません）: {path}")
    with open(path, "w", encoding="utf-8") as f:
        json.dump(network_to_dict(network), f, ensure_ascii=False)
