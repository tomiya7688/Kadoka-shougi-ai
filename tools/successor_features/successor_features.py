#!/usr/bin/env python3
"""Successor Features / GPI の核（標準ライブラリのみ、ゲーム非依存）。

報酬を r(s, a) = φ(s, a) · w と分解する。φ は特徴ベクトル、w は報酬の好み（style・risk・tempo 等の重み）。
後継特徴 ψ(s, a) = E[Σ γ^t φ_t] は特徴の占有量であり、w を含まない。
そのため同じ ψ から w を変えるだけで別の Q（Q = ψ · w）と別の Policy を作れる。
GPI（Generalized Policy Improvement）は、複数の ψ_i と複数の w_j の中から
max_i max_j ψ_i(s, a) · w_j を最大にする合法手を選ぶ。

学習は経験（遷移）からの TD 更新で行う。結果（勝敗）からは、勝った対局と負けた対局の特徴平均の差で w を調整する。
抽象特徴（tempo、risk、mobility、resource、stability）とゲーム固有特徴を分け、
抽象特徴だけの ψ を別ゲームへ転移して、転移の利得と negative transfer を記録する。

使い方:
  from successor_features import FeatureSpec, SuccessorTable, gpi_action
  spec = FeatureSpec(("tempo", "material"), ("abstract", "game_specific"))

このモジュールは局面の特徴抽出やゲーム固有の対局を含まない（依存: 局面特徴の定義 #258、対局評価と AI Pool 登録）。
"""

from __future__ import annotations

import math
from collections.abc import Callable, Hashable, Iterable, Mapping, Sequence
from dataclasses import dataclass
from typing import Any

GAME_SPECIFIC = "game_specific"
ABSTRACT = "abstract"
FEATURE_KINDS = (GAME_SPECIFIC, ABSTRACT)

# 抽象特徴の名前。ゲームに依らない語だけを使う（#258 の decision concepts と揃える）。
ABSTRACT_FEATURE_NAMES = ("tempo", "risk", "mobility", "resource", "stability")

# style・risk・tempo 等の重みの既定プリセット。抽象特徴だけを使うので、ゲームを変えても同じ意味で使える。
WEIGHT_PRESETS: dict[str, dict[str, float]] = {
    "style_balanced": {"mobility": 1.0, "stability": 1.0},
    "style_attack": {"mobility": 1.0, "tempo": 1.0, "risk": 0.5},
    "risk_averse": {"risk": -1.0, "stability": 1.0},
    "tempo_fast": {"tempo": 1.0, "mobility": 0.5},
}


# {
#   "責務": "特徴の名前と種別（抽象かゲーム固有か）の対応を保持する",
#   "処理": ["名前の重複と種別の値を検査する", "抽象特徴とゲーム固有特徴の添字を返す"],
#   "引数": {"names": "特徴名の列", "kinds": "各特徴の種別（abstract または game_specific）の列"},
#   "戻り値": "FeatureSpec",
#   "フィールド": {"names": "特徴名のタプル", "kinds": "種別のタプル"},
#   "エラー": "名前の重複、長さの不一致、未知の種別は ValueError",
#   "補足": ["φ の添字と names の添字は一致する"]
# }
@dataclass(frozen=True)
class FeatureSpec:
    names: tuple[str, ...]
    kinds: tuple[str, ...]

    def __post_init__(self) -> None:
        if len(self.names) != len(self.kinds):
            raise ValueError("names と kinds の長さが一致しません")
        if len(set(self.names)) != len(self.names):
            raise ValueError("特徴名が重複しています")
        for kind in self.kinds:
            if kind not in FEATURE_KINDS:
                raise ValueError(f"未知の特徴種別です: {kind!r}")

    # {
    #   "責務": "抽象特徴の添字を昇順で返す",
    #   "処理": ["kinds が abstract の添字を集める"],
    #   "引数": "なし",
    #   "戻り値": "抽象特徴の添字の list",
    #   "補足": ["ゲーム固有特徴を除いた射影に使う"]
    # }
    def abstract_indices(self) -> list[int]:
        return [i for i, kind in enumerate(self.kinds) if kind == ABSTRACT]

    # {
    #   "責務": "ゲーム固有特徴の添字を昇順で返す",
    #   "処理": ["kinds が game_specific の添字を集める"],
    #   "引数": "なし",
    #   "戻り値": "ゲーム固有特徴の添字の list",
    #   "補足": ["抽象特徴と互いに素である"]
    # }
    def game_specific_indices(self) -> list[int]:
        return [i for i, kind in enumerate(self.kinds) if kind == GAME_SPECIFIC]


# {
#   "責務": "特徴ベクトルの形と値を検査し、float の list に直す",
#   "処理": ["list か tuple であることを確かめる", "長さが dim と一致することを確かめる",
#           "各要素が bool でない有限の数であることを確かめる"],
#   "引数": {"values": "特徴ベクトル", "dim": "期待する次元", "label": "エラー文に使う名前"},
#   "戻り値": "float の list",
#   "エラー": "形式が不正なら ValueError",
#   "補足": ["bool は数として扱わない（True を 1 としない）"]
# }
def _check_vector(values: Any, dim: int, label: str) -> list[float]:
    if not isinstance(values, (list, tuple)):
        raise ValueError(f"{label} は list か tuple である必要があります")
    if len(values) != dim:
        raise ValueError(f"{label} の長さが {dim} ではありません: {len(values)}")
    result: list[float] = []
    for value in values:
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"{label} の要素は数である必要があります: {value!r}")
        if not math.isfinite(value):
            raise ValueError(f"{label} の要素が有限ではありません: {value!r}")
        result.append(float(value))
    return result


# {
#   "責務": "2 つのベクトルの内積を返す（ψ · w や φ · w に使う）",
#   "処理": ["長さが一致することを確かめる", "要素ごとの積の和を返す"],
#   "引数": {"a": "ベクトル", "b": "ベクトル"},
#   "戻り値": "内積の float",
#   "エラー": "長さが違う場合 ValueError",
#   "補足": ["w を変えても ψ は変わらない（ψ は φ だけから学ぶ）"]
# }
def dot(a: Sequence[float], b: Sequence[float]) -> float:
    if len(a) != len(b):
        raise ValueError("内積の長さが一致しません")
    return float(sum(x * y for x, y in zip(a, b)))


# {
#   "責務": "後継特徴の表を保持し、遷移ごとの TD 更新で学習する（報酬の好み w には依存しない）",
#   "処理": ["(state, action) ごとに ψ のベクトルを保持する", "未観測の組は零ベクトルとして扱う",
#           "TD 更新で ψ(s,a) を φ + γ ψ(s',a') へ近づける"],
#   "引数": {"dim": "特徴の次元", "gamma": "割引率（0 以上 1 以下）", "alpha": "学習率（0 より大きく 1 以下）"},
#   "戻り値": "SuccessorTable",
#   "フィールド": {"_table": "(state, action) から ψ の list への辞書"},
#   "エラー": "次元・割引率・学習率が範囲外なら ValueError",
#   "補足": ["state は hashable である必要がある"]
# }
class SuccessorTable:
    def __init__(self, dim: int, gamma: float = 0.9, alpha: float = 0.1) -> None:
        if isinstance(dim, bool) or not isinstance(dim, int) or dim <= 0:
            raise ValueError("dim は 1 以上の整数である必要があります")
        if not (0.0 <= gamma <= 1.0):
            raise ValueError("gamma は 0 以上 1 以下である必要があります")
        if not (0.0 < alpha <= 1.0):
            raise ValueError("alpha は 0 より大きく 1 以下である必要があります")
        self._dim = dim
        self._gamma = float(gamma)
        self._alpha = float(alpha)
        self._table: dict[tuple[Hashable, Hashable], list[float]] = {}

    # {
    #   "責務": "次元を返す",
    #   "処理": ["内部の dim を返す"],
    #   "引数": "なし",
    #   "戻り値": "int",
    #   "補足": ["他のベクトルとの長さ検査に使う"]
    # }
    @property
    def dim(self) -> int:
        return self._dim

    # {
    #   "責務": "保持している (state, action) の組の数を返す",
    #   "処理": ["辞書の要素数を返す"],
    #   "引数": "なし",
    #   "戻り値": "int",
    #   "補足": ["学習の進み具合の確認に使う"]
    # }
    def __len__(self) -> int:
        return len(self._table)

    # {
    #   "責務": "(state, action) の ψ を返す（未観測なら零ベクトル）",
    #   "処理": ["表を引く", "コピーを返す（呼び出し側が表を壊さないように）"],
    #   "引数": {"state": "局面を表す hashable な値", "action": "手を表す hashable な値"},
    #   "戻り値": "ψ の float の list",
    #   "補足": ["未観測の組は零ベクトル（学習前の既定値）"]
    # }
    def get(self, state: Hashable, action: Hashable) -> list[float]:
        found = self._table.get((state, action))
        return list(found) if found is not None else [0.0] * self._dim

    # {
    #   "責務": "1 遷移の経験で ψ(s, a) を TD 更新する",
    #   "処理": ["φ の形を検査する", "終局なら次の ψ を零とし、そうでなければ ψ(s', a') を使う",
    #           "目標 φ + γψ(s', a') へ学習率 α で近づける", "更新前後の差の最大値を返す"],
    #   "引数": {"state": "s", "action": "a", "phi": "φ(s, a)", "next_state": "s'",
    #           "next_action": "次の手 a'（終局なら None 可）", "done": "終局かどうか"},
    #   "戻り値": "TD 誤差（絶対値の最大）の float",
    #   "エラー": "φ の形が不正、または終局でなく next_action が None の場合 ValueError",
    #   "補足": ["報酬 r = φ · w は使わない（w は評価時に掛ける）"]
    # }
    def td_update(
        self,
        state: Hashable,
        action: Hashable,
        phi: Sequence[float],
        next_state: Hashable,
        next_action: Hashable | None,
        done: bool,
    ) -> float:
        feature = _check_vector(phi, self._dim, "phi")
        current = self.get(state, action)
        if done:
            following = [0.0] * self._dim
        else:
            if next_action is None:
                raise ValueError("終局でない遷移には next_action が必要です")
            following = self.get(next_state, next_action)
        target = [f + self._gamma * n for f, n in zip(feature, following)]
        updated = [c + self._alpha * (t - c) for c, t in zip(current, target)]
        self._table[(state, action)] = updated
        return max(abs(t - c) for t, c in zip(target, current))


# {
#   "責務": "遷移の列で ψ を TD 更新し、更新回数と最大 TD 誤差を返す（経験からの学習）",
#   "処理": ["各遷移の必須キーを確かめる", "遷移ごとに td_update を呼ぶ", "件数と最大誤差を集計する"],
#   "引数": {"table": "更新する SuccessorTable", "transitions": "遷移 dict の列（state, action, phi, next_state, next_action, done）"},
#   "戻り値": "{\"updates\": int, \"max_td_error\": float} の dict",
#   "エラー": "必須キーがない、または td_update が ValueError を送出した場合 ValueError",
#   "補足": ["遷移は時系列順に渡す（SARSA 型の next_action を使う）"]
# }
def learn_from_transitions(table: SuccessorTable, transitions: Iterable[Mapping[str, Any]]) -> dict[str, Any]:
    required = ("state", "action", "phi", "next_state", "next_action", "done")
    updates = 0
    max_error = 0.0
    for index, step in enumerate(transitions):
        missing = [key for key in required if key not in step]
        if missing:
            raise ValueError(f"遷移 {index} に必要なキーがありません: {missing}")
        error = table.td_update(
            step["state"], step["action"], step["phi"], step["next_state"], step["next_action"], bool(step["done"])
        )
        updates += 1
        max_error = max(max_error, error)
    return {"updates": updates, "max_td_error": max_error}


# {
#   "責務": "報酬の好み w で ψ から Q(s, a) = ψ(s, a) · w を計算する",
#   "処理": ["ψ(s, a) を表から取り出す", "w との内積を返す"],
#   "引数": {"table": "ψ の表", "state": "局面", "action": "手", "w": "報酬の好み"},
#   "戻り値": "Q の float",
#   "エラー": "w の長さが次元と違う場合 ValueError",
#   "補足": ["同じ表でも w が違えば Q が違う（style・risk・tempo の切り替え）"]
# }
def q_value(table: SuccessorTable, state: Hashable, action: Hashable, w: Sequence[float]) -> float:
    return dot(table.get(state, action), _check_vector(w, table.dim, "w"))


# {
#   "責務": "特徴ベクトル φ と好み w から報酬 r = φ · w を計算する",
#   "処理": ["φ と w の形を検査する", "内積を返す"],
#   "引数": {"phi": "特徴ベクトル", "w": "報酬の好み"},
#   "戻り値": "報酬の float",
#   "エラー": "形が不正な場合 ValueError",
#   "補足": ["評価や結果の確認に使う"]
# }
def reward(phi: Sequence[float], w: Sequence[float]) -> float:
    if len(phi) != len(w):
        raise ValueError("phi と w の長さが一致しません")
    return dot(_check_vector(phi, len(phi), "phi"), _check_vector(w, len(w), "w"))


@dataclass(frozen=True)
class GpiChoice:
    action: Hashable
    value: float
    policy_index: int
    preference_index: int


# {
#   "責務": "GPI で合法手を 1 つ選ぶ（max_i max_j ψ_i(s,a) · w_j が最大の手）",
#   "処理": ["合法手が空なら失敗する", "各合法手について全 (i, j) の組の Q を調べる",
#           "同点は先に現れた手と組を残す（決定的な選択）"],
#   "引数": {"tables": "policy ごとの ψ の表の list", "weights": "好み w の list",
#           "state": "局面", "legal_actions": "合法手の list"},
#   "戻り値": "GpiChoice（手、値、policy の添字、好みの添字）",
#   "エラー": "合法手が空、tables や weights が空、次元が合わない場合 ValueError",
#   "補足": ["単一の policy と単一の w なら通常の greedy と同じ"]
# }
def gpi_action(
    tables: Sequence[SuccessorTable],
    weights: Sequence[Sequence[float]],
    state: Hashable,
    legal_actions: Sequence[Hashable],
) -> GpiChoice:
    if not tables or not weights:
        raise ValueError("tables と weights は 1 つ以上必要です")
    if not legal_actions:
        raise ValueError("合法手が空です")
    best: GpiChoice | None = None
    for action in legal_actions:
        for i, table in enumerate(tables):
            for j, w in enumerate(weights):
                value = q_value(table, state, action, w)
                if best is None or value > best.value:
                    best = GpiChoice(action, value, i, j)
    assert best is not None
    return best


# {
#   "責務": "1 つの ψ と 1 つの好み w で greedy に手を選ぶ",
#   "処理": ["gpi_action を 1 つの表と 1 つの w で呼ぶ", "手だけを返す"],
#   "引数": {"table": "ψ の表", "w": "好み", "state": "局面", "legal_actions": "合法手の list"},
#   "戻り値": "選ばれた手",
#   "エラー": "gpi_action と同じ",
#   "補足": ["Policy の比較（重みを変えると手が変わるか）に使う"]
# }
def greedy_action(
    table: SuccessorTable, w: Sequence[float], state: Hashable, legal_actions: Sequence[Hashable]
) -> Hashable:
    return gpi_action([table], [w], state, legal_actions).action


# {
#   "責務": "同じ ψ から 2 つの好み w_a と w_b で作った Policy が、どの程度違う手を選ぶかを返す",
#   "処理": ["各局面で両方の greedy 手を求める", "違った局面の割合を求める"],
#   "引数": {"table": "ψ の表", "w_a": "好み A", "w_b": "好み B", "positions": "(state, legal_actions) の list"},
#   "戻り値": "{\"n\": int, \"disagreement_rate\": float} の dict",
#   "エラー": "局面が空、または合法手が空の局面がある場合 ValueError",
#   "補足": ["0 なら重みを変えても Policy は変わらない"]
# }
def policy_disagreement(
    table: SuccessorTable,
    w_a: Sequence[float],
    w_b: Sequence[float],
    positions: Sequence[tuple[Hashable, Sequence[Hashable]]],
) -> dict[str, Any]:
    if not positions:
        raise ValueError("局面が空です")
    differ = 0
    for state, legal in positions:
        if greedy_action(table, w_a, state, legal) != greedy_action(table, w_b, state, legal):
            differ += 1
    return {"n": len(positions), "disagreement_rate": differ / len(positions)}


# {
#   "責務": "プリセット名から、特徴名に沿った好み w のベクトルを作る",
#   "処理": ["プリセットの名前を確かめる", "プリセットの特徴名が spec にあるか確かめる",
#           "spec の順に重みを並べ、無い特徴は 0 とする"],
#   "引数": {"name": "WEIGHT_PRESETS のキー", "spec": "特徴の定義"},
#   "戻り値": "好み w の float の list",
#   "エラー": "未知のプリセット、または spec に無い特徴を含む場合 ValueError",
#   "補足": ["抽象特徴だけのプリセットは、どのゲームの spec にも使える"]
# }
def preset_weights(name: str, spec: FeatureSpec) -> list[float]:
    if name not in WEIGHT_PRESETS:
        raise ValueError(f"未知のプリセットです: {name!r}")
    preset = WEIGHT_PRESETS[name]
    unknown = [key for key in preset if key not in spec.names]
    if unknown:
        raise ValueError(f"spec に無い特徴があります: {unknown}")
    return [float(preset.get(feature, 0.0)) for feature in spec.names]


# {
#   "責務": "特徴ベクトルから抽象特徴だけを取り出す（ゲーム固有特徴を除く）",
#   "処理": ["spec の抽象特徴の添字で φ を並べる"],
#   "引数": {"spec": "特徴の定義", "phi": "全特徴のベクトル"},
#   "戻り値": "抽象特徴だけの float の list",
#   "エラー": "phi の長さが spec と違う場合 ValueError",
#   "補足": ["抽象だけの SuccessorTable（dim は抽象特徴の数）に渡す"]
# }
def abstract_projection(spec: FeatureSpec, phi: Sequence[float]) -> list[float]:
    values = _check_vector(phi, len(spec.names), "phi")
    return [values[i] for i in spec.abstract_indices()]


# {
#   "責務": "結果（勝敗）から好み w を調整する（勝った対局と負けた対局の特徴平均の差で動かす）",
#   "処理": ["両方の特徴の列が空でないか確かめる", "各列の平均を求める",
#           "w に learning_rate × (勝ちの平均 − 負けの平均) を足す"],
#   "引数": {"w": "現在の好み", "won_features": "勝った対局の φ の list",
#           "lost_features": "負けた対局の φ の list", "learning_rate": "調整の大きさ（正の数）"},
#   "戻り値": "調整後の好み w の list",
#   "エラー": "列が空、形が不正、学習率が正でない場合 ValueError",
#   "補足": ["引き分けは呼び出し側で除く", "ψ は変えない（w だけを結果から調整する）"]
# }
def adjust_preference(
    w: Sequence[float],
    won_features: Sequence[Sequence[float]],
    lost_features: Sequence[Sequence[float]],
    learning_rate: float = 0.1,
) -> list[float]:
    if not won_features or not lost_features:
        raise ValueError("勝ちと負けの両方の対局が必要です")
    if learning_rate <= 0.0 or not math.isfinite(learning_rate):
        raise ValueError("learning_rate は正の有限な数である必要があります")
    base = _check_vector(w, len(w), "w")
    won_mean = _mean_of(won_features, len(base))
    lost_mean = _mean_of(lost_features, len(base))
    return [b + learning_rate * (p - q) for b, p, q in zip(base, won_mean, lost_mean)]


# {
#   "責務": "特徴ベクトルの列の要素ごとの平均を求める",
#   "処理": ["各ベクトルの形を検査する", "要素ごとに合計して件数で割る"],
#   "引数": {"rows": "特徴ベクトルの列", "dim": "期待する次元"},
#   "戻り値": "平均ベクトルの list",
#   "エラー": "形が不正な場合 ValueError",
#   "補足": ["adjust_preference の内部で使う"]
# }
def _mean_of(rows: Sequence[Sequence[float]], dim: int) -> list[float]:
    total = [0.0] * dim
    for row in rows:
        values = _check_vector(row, dim, "特徴")
        total = [t + v for t, v in zip(total, values)]
    return [t / len(rows) for t in total]


@dataclass(frozen=True)
class TransferSample:
    state: Hashable
    legal_actions: tuple[Hashable, ...]
    returns: Mapping[Hashable, float]


# {
#   "責務": "対象ゲームの教師付き局面で、手を選ぶ方法の後悔（最善との差）と一致率を測る",
#   "処理": ["各局面で選ばれた手を choose で求める", "その手の期待リターンが返っているか確かめる",
#           "最善の期待リターンとの差（後悔）と最善手との一致を集計する"],
#   "引数": {"choose": "(state, legal_actions) から手を返す関数", "samples": "TransferSample の列"},
#   "戻り値": "{\"n\": int, \"mean_regret\": float, \"agreement_rate\": float} の dict",
#   "エラー": "samples が空、選ばれた手が returns に無い場合 ValueError",
#   "補足": ["後悔は小さいほど良い"]
# }
def evaluate_choices(
    choose: Callable[[Hashable, Sequence[Hashable]], Hashable], samples: Sequence[TransferSample]
) -> dict[str, Any]:
    if not samples:
        raise ValueError("評価の局面が空です")
    regret_total = 0.0
    agree = 0
    for sample in samples:
        chosen = choose(sample.state, sample.legal_actions)
        if chosen not in sample.returns:
            raise ValueError(f"選ばれた手に期待リターンがありません: {chosen!r}")
        best = max(sample.returns[action] for action in sample.legal_actions)
        regret_total += best - sample.returns[chosen]
        if sample.returns[chosen] == best:
            agree += 1
    count = len(samples)
    return {"n": count, "mean_regret": regret_total / count, "agreement_rate": agree / count}


# {
#   "責務": "抽象特徴の転移方法と転移なしの基準を比べ、転移の利得と negative transfer を記録する",
#   "処理": ["両方の方法を evaluate_choices で評価する", "利得 = 基準の後悔 − 転移の後悔 を求める",
#           "利得が負なら negative_transfer を真にする"],
#   "引数": {"transfer_choose": "転移を使う選択関数", "baseline_choose": "転移なしの選択関数",
#           "samples": "対象ゲームの TransferSample の列"},
#   "戻り値": "transfer、baseline、transfer_gain、negative_transfer を持つ dict",
#   "エラー": "evaluate_choices と同じ",
#   "補足": ["negative_transfer は結果として必ず記録する（隠さない）"]
# }
def transfer_report(
    transfer_choose: Callable[[Hashable, Sequence[Hashable]], Hashable],
    baseline_choose: Callable[[Hashable, Sequence[Hashable]], Hashable],
    samples: Sequence[TransferSample],
) -> dict[str, Any]:
    transfer = evaluate_choices(transfer_choose, samples)
    baseline = evaluate_choices(baseline_choose, samples)
    gain = baseline["mean_regret"] - transfer["mean_regret"]
    return {
        "transfer": transfer,
        "baseline": baseline,
        "transfer_gain": gain,
        "negative_transfer": gain < 0.0,
    }
