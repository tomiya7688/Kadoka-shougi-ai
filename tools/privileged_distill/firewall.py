"""Privilege Firewall: 特権情報の可視性クラスと、生徒（deploy）入力の境界を定める（Issue #316）。

生徒は DeployInput 以外を受け取れません。特権項目は DeployInput を作る段階で構造的に除外され、
設定の on/off ではなく型と schema で遮断します。
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum
from typing import Any, Callable, Dict, Mapping, Sequence, Tuple

import numpy as np


class Visibility(str, Enum):
    # {
    #   "責務": {"Visibility": "特徴量・targetの可視性クラスを表す列挙"},
    #   "処理": ["DEPLOY_VISIBLE だけが本番の生徒入力になる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "補足": {"TARGET_ONLY": "学習の教師信号。生徒入力にはならない"}
    # }
    DEPLOY_VISIBLE = "DEPLOY_VISIBLE"
    TRAIN_PRIVILEGED = "TRAIN_PRIVILEGED"
    POST_GAME_ONLY = "POST_GAME_ONLY"
    TEACHER_INTERNAL = "TEACHER_INTERNAL"
    TARGET_ONLY = "TARGET_ONLY"


class FirewallViolation(ValueError):
    # {
    #   "責務": {"FirewallViolation": "可視性境界を破る入出力を表す例外"},
    #   "処理": ["ValueError を継承し、違反の内容を文字列で保持する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"FirewallViolation": "境界違反そのもの"}
    # }
    pass


# {
#   "責務": {"FeatureSpec": "1 項目の名前と可視性を表す不変の記述"},
#   "処理": ["名前と Visibility を保持する"],
#   "引数": {"name": "項目名", "visibility": "可視性クラス"},
#   "戻り値": {},
#   "フィールド": {"name": "項目名", "visibility": "可視性クラス"}
# }
@dataclass(frozen=True)
class FeatureSpec:
    name: str
    visibility: Visibility

    # {
    #   "責務": {"__post_init__": "名前と可視性の型を検査する"},
    #   "処理": ["名前が空でないことと Visibility であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"FirewallViolation": "名前が空、または可視性が未知"}
    # }
    def __post_init__(self) -> None:
        if not self.name or not isinstance(self.name, str):
            raise FirewallViolation("項目名は空でない文字列です")
        if not isinstance(self.visibility, Visibility):
            raise FirewallViolation(f"可視性が未知です: {self.visibility!r}")


# {
#   "責務": {"Schema": "項目と可視性の対応を版付きで持つ schema（visibility-aware dataset schema）"},
#   "処理": ["項目名の一意性を検査し、可視性ごとの項目を引けるようにする"],
#   "引数": {"version": "schema の版", "features": "FeatureSpec の列"},
#   "戻り値": {},
#   "フィールド": {"version": "schema の版", "features": "項目の列（schema の順序は入力テンソルの順序）"}
# }
@dataclass(frozen=True)
class Schema:
    version: str
    features: Tuple[FeatureSpec, ...]

    # {
    #   "責務": {"__post_init__": "版と項目の整合性を検査する"},
    #   "処理": ["版が空でないこと、項目名が重複しないことを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {"FirewallViolation": "版が空、または項目名が重複"}
    # }
    def __post_init__(self) -> None:
        if not self.version:
            raise FirewallViolation("schema の版は空にできません")
        names = [f.name for f in self.features]
        if len(set(names)) != len(names):
            raise FirewallViolation("項目名が重複しています")

    # {
    #   "責務": {"visibility_of": "項目名から可視性を返す"},
    #   "処理": ["schema に無い名前は境界違反として拒否する"],
    #   "引数": {"name": "項目名"},
    #   "戻り値": {"visibility": "可視性クラス"},
    #   "エラー": {"FirewallViolation": "未知の項目名"}
    # }
    def visibility_of(self, name: str) -> Visibility:
        for spec in self.features:
            if spec.name == name:
                return spec.visibility
        raise FirewallViolation(f"schema に無い項目です: {name}")

    # {
    #   "責務": {"deploy_names": "本番で観測できる項目名を schema の順に返す"},
    #   "処理": ["DEPLOY_VISIBLE の項目を順に集める"],
    #   "引数": {},
    #   "戻り値": {"names": "項目名のタプル"},
    #   "補足": {"順序": "生徒の入力テンソルの並びはこの順序に固定する"}
    # }
    def deploy_names(self) -> Tuple[str, ...]:
        return tuple(f.name for f in self.features if f.visibility is Visibility.DEPLOY_VISIBLE)

    # {
    #   "責務": {"privileged_names": "DEPLOY_VISIBLE 以外の項目名を返す"},
    #   "処理": ["DEPLOY_VISIBLE 以外の項目を順に集める"],
    #   "引数": {},
    #   "戻り値": {"names": "項目名のタプル"},
    #   "補足": {"用途": "randomize 検査（漏洩検査）で差し替える対象になる"}
    # }
    def privileged_names(self) -> Tuple[str, ...]:
        return tuple(f.name for f in self.features if f.visibility is not Visibility.DEPLOY_VISIBLE)


_CREATE = object()


# {
#   "責務": {"DeployInput": "本番で観測できる項目だけを持つ生徒入力（型で境界を強制する）"},
#   "処理": ["from_mapping でだけ作る", "値は float32 の 1 次元配列として schema の順に並べる"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {"schema_version": "作成元 schema の版", "values": "項目名から配列への写像（DEPLOY_VISIBLE のみ）"},
#   "補足": {"直接生成の禁止": "コンストラクタは内部トークンを要求し、外部からの組立てを拒否する"}
# }
class DeployInput:
    __slots__ = ("schema_version", "_names", "_values", "_vector")

    # {
    #   "責務": {"__init__": "内部専用の生成。外部は from_mapping を使う"},
    #   "処理": ["トークンを検査し、値を保持する"],
    #   "引数": {"token": "内部トークン", "schema_version": "版", "names": "項目名", "values": "値", "vector": "連結ベクトル"},
    #   "戻り値": {},
    #   "エラー": {"FirewallViolation": "トークンが無い（外部からの直接生成）"}
    # }
    def __init__(self, token: object, schema_version: str, names: Tuple[str, ...], values: Dict[str, np.ndarray], vector: np.ndarray) -> None:
        if token is not _CREATE:
            raise FirewallViolation("DeployInput は from_mapping でのみ作れます")
        self.schema_version = schema_version
        self._names = names
        self._values = values
        self._vector = vector

    # {
    #   "責務": {"from_mapping": "観測値の辞書を schema で検査し、生徒入力を作る"},
    #   "処理": [
    #     "未知の項目・特権項目・不足項目を拒否する",
    #     "DEPLOY_VISIBLE の値を float32 にして schema の順に連結する"
    #   ],
    #   "引数": {"schema": "schema", "mapping": "項目名から値への辞書"},
    #   "戻り値": {"deploy_input": "生徒入力"},
    #   "エラー": {"FirewallViolation": "未知・特権・不足の項目がある"}
    # }
    @classmethod
    def from_mapping(cls, schema: Schema, mapping: Mapping[str, Any]) -> "DeployInput":
        for key in mapping:
            visibility = schema.visibility_of(key)
            if visibility is not Visibility.DEPLOY_VISIBLE:
                raise FirewallViolation(f"特権項目を生徒入力へ渡せません: {key} ({visibility.value})")
        names = schema.deploy_names()
        missing = [n for n in names if n not in mapping]
        if missing:
            raise FirewallViolation(f"生徒入力に不足している項目: {missing}")
        values = {n: np.asarray(mapping[n], dtype=np.float32) for n in names}
        vector = np.concatenate([values[n].reshape(-1) for n in names]) if names else np.zeros(0, np.float32)
        return cls(_CREATE, schema.version, names, values, vector)

    # {
    #   "責務": {"vector": "連結された生徒入力を返す"},
    #   "処理": ["float32 の 1 次元配列を返す（呼出し側で書換えない前提の複製）"],
    #   "引数": {},
    #   "戻り値": {"vector": "float32 の 1 次元配列"}
    # }
    @property
    def vector(self) -> np.ndarray:
        return self._vector.copy()

    # {
    #   "責務": {"value": "項目の値を返す"},
    #   "処理": ["DEPLOY_VISIBLE の項目だけを返す"],
    #   "引数": {"name": "項目名"},
    #   "戻り値": {"value": "値の複製"},
    #   "エラー": {"FirewallViolation": "生徒入力に無い項目"}
    # }
    def value(self, name: str) -> np.ndarray:
        if name not in self._values:
            raise FirewallViolation(f"生徒入力に無い項目です: {name}")
        return self._values[name].copy()

    # {
    #   "責務": {"names": "生徒入力の項目名を返す"},
    #   "処理": ["保持している項目名を返す"],
    #   "引数": {},
    #   "戻り値": {"names": "項目名のタプル"}
    # }
    @property
    def names(self) -> Tuple[str, ...]:
        return self._names


# {
#   "責務": {"split_sample": "1 サンプルの観測値を生徒入力と特権入力に分ける"},
#   "処理": [
#     "schema に無い項目を拒否する",
#     "DEPLOY_VISIBLE を生徒側へ、それ以外を特権側へ振り分ける"
#   ],
#   "引数": {"schema": "schema", "raw": "項目名から値への辞書"},
#   "戻り値": {"deploy": "生徒側の辞書", "privileged": "特権側の辞書"},
#   "エラー": {"FirewallViolation": "未知の項目がある"}
# }
def split_sample(schema: Schema, raw: Mapping[str, Any]) -> Tuple[Dict[str, Any], Dict[str, Any]]:
    deploy: Dict[str, Any] = {}
    privileged: Dict[str, Any] = {}
    for key, value in raw.items():
        if schema.visibility_of(key) is Visibility.DEPLOY_VISIBLE:
            deploy[key] = value
        else:
            privileged[key] = value
    return deploy, privileged


# {
#   "責務": {"StudentOutput": "生徒の出力（方策・価値・不確実性・エントロピー）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "policy": "方策の確率（和 1）",
#     "value": "価値（-1 から 1）",
#     "uncertainty": "不確実性（0 以上）",
#     "entropy": "方策のエントロピー"
#   }
# }
@dataclass(frozen=True)
class StudentOutput:
    policy: np.ndarray
    value: float
    uncertainty: float
    entropy: float


StudentFn = Callable[[DeployInput], StudentOutput]


# {
#   "責務": {"run_student": "生徒関数を DeployInput だけで呼ぶ（境界の実行時検査）"},
#   "処理": ["引数の型を検査し、生徒関数を呼ぶ", "出力の型を検査する"],
#   "引数": {"student": "生徒関数", "deploy_input": "生徒入力"},
#   "戻り値": {"output": "生徒の出力"},
#   "エラー": {"FirewallViolation": "DeployInput 以外、または StudentOutput 以外を受け取った"}
# }
def run_student(student: StudentFn, deploy_input: Any) -> StudentOutput:
    if not isinstance(deploy_input, DeployInput):
        raise FirewallViolation("生徒は DeployInput 以外を受け取れません")
    output = student(deploy_input)
    if not isinstance(output, StudentOutput):
        raise FirewallViolation("生徒の出力は StudentOutput でなければなりません")
    return output


__all__: Sequence[str] = (
    "Visibility",
    "FirewallViolation",
    "FeatureSpec",
    "Schema",
    "DeployInput",
    "StudentOutput",
    "StudentFn",
    "split_sample",
    "run_student",
)
