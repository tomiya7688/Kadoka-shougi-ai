"""学習器の共通契約（Trainer family）。学習本体・Core・対局評価には依存せず、学習方式の設定と学習sampleの検証、checkpoint の照合、純粋な計算（n-step、λ-return、AWR重み）を定める。"""

from __future__ import annotations

import hashlib
import json
import math
from dataclasses import dataclass, field
from typing import Any, Mapping, Protocol

# 学習方式の識別子。Issue #211 の対象一覧（TD・Policy・Value・Q・Offline RL・League・Distillation・Multi-task・Ensemble）に対応する。
FAMILIES = (
    "td",
    "n_step",
    "td_lambda",
    "policy",
    "value",
    "q",
    "policy_value",
    "offline_awr",
    "self_play_league",
    "distillation",
    "multi_task",
    "ensemble",
)

# 教師値の種類。teacher_target の鍵として使う。
TARGET_KINDS = ("policy", "value", "action_value", "advantage")

# 学習sampleの生成元。relabel は生成元ではなく relabel_history に記録する。
SOURCE_TYPES = ("self_play", "league", "human", "teacher")

# 割引率と trace 減衰の既定値。既存の td_value_baseline（training_template_registry.cpp）の既定値に合わせる。
DEFAULT_DISCOUNT = 0.99
DEFAULT_TRACE_DECAY = 0.8

# AWR の温度と重みの上限。既存の類似実装がないため未確定（#211）。学習本体の実装時に調整する。
DEFAULT_AWR_BETA = 1.0  # #211
DEFAULT_AWR_MAX_WEIGHT = 20.0  # #211

# sample の必須項目と任意項目。
REQUIRED_SAMPLE_KEYS = frozenset(
    {
        "sample_id",
        "observed_action",
        "teacher_target",
        "source",
        "confidence",
        "relabel_history",
        "provenance",
    }
)
OPTIONAL_SAMPLE_KEYS = frozenset({"task_id"})

# 学習方式ごとに teacher_target へ必要な教師値の種類。
FAMILY_TARGETS = {
    "td": frozenset({"value"}),
    "n_step": frozenset({"value"}),
    "td_lambda": frozenset({"value"}),
    "policy": frozenset({"policy"}),
    "value": frozenset({"value"}),
    "q": frozenset({"action_value"}),
    "policy_value": frozenset({"policy", "value"}),
    "offline_awr": frozenset({"advantage"}),
    "self_play_league": frozenset({"policy", "value"}),
    "distillation": frozenset({"policy", "value"}),
    "multi_task": frozenset({"value"}),
    "ensemble": frozenset({"value"}),
}

# 学習方式ごとに許される生成元。ここにない方式は生成元を制限しない。
FAMILY_SOURCES = {
    "self_play_league": frozenset({"self_play", "league"}),
    "distillation": frozenset({"teacher"}),
}

# 学習方式ごとに設定へ必要な項目（既定値を埋めた後に確かめる）。
FAMILY_REQUIRED_HYPERPARAMETERS = {
    "td": ("discount",),
    "n_step": ("discount", "n_steps"),
    "td_lambda": ("discount", "trace_decay"),
    "offline_awr": ("awr_beta", "awr_max_weight"),
    "distillation": ("teacher_id",),
    "multi_task": ("task_ids",),
    "ensemble": ("member_count",),
}

# 学習方式ごとの既定値。設定に無い項目だけ埋める。
FAMILY_DEFAULTS = {
    "td": {"discount": DEFAULT_DISCOUNT},
    "n_step": {"discount": DEFAULT_DISCOUNT},
    "td_lambda": {"discount": DEFAULT_DISCOUNT, "trace_decay": DEFAULT_TRACE_DECAY},
    "offline_awr": {"awr_beta": DEFAULT_AWR_BETA, "awr_max_weight": DEFAULT_AWR_MAX_WEIGHT},
}

# 整数として扱う設定項目と、その下限。
INT_HYPERPARAMETER_MINIMUM = {"n_steps": 1, "member_count": 2}

# 有限の実数として扱う設定項目の範囲。形式は（下限、下限が開区間か、上限（なしは None）、上限が開区間か）。
REAL_HYPERPARAMETER_RANGE = {
    "discount": (0.0, True, 1.0, False),
    "trace_decay": (0.0, False, 1.0, False),
    "awr_beta": (0.0, True, None, False),
    "awr_max_weight": (0.0, True, None, False),
}


# {
#   "責務": {"TrainerContractError": "学習方式・学習設定・学習sampleが契約に合わないことを表す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"TrainerContractError": "検証に失敗したとき送出される"}
# }
class TrainerContractError(ValueError):
    pass


# {
#   "責務": {"ResumeMismatchError": "checkpoint の設定識別子や dataset 版が一致せず、再開できないことを表す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ResumeMismatchError": "check_resume で照合が一致しないとき送出される"}
# }
class ResumeMismatchError(TrainerContractError):
    pass


# {
#   "責務": {"TrainerSpec": "学習方式の設定（方式・種・dataset 版・ハイパーパラメータ）を保持する"},
#   "フィールド": {
#     "family": "学習方式の識別子（FAMILIES のいずれか）",
#     "seed": "入力順などに使う乱数の種（0以上の整数）",
#     "dataset_version": "学習に使う dataset の版（空不可）",
#     "hyperparameters": "学習設定の値（数値・文字列・文字列の配列）"
#   },
#   "補足": "config_hash は既定値を埋めた後の内容から作るため、既定値の有無で識別子が変わらない"
# }
@dataclass(frozen=True)
class TrainerSpec:
    family: str
    seed: int
    dataset_version: str
    hyperparameters: Mapping[str, Any] = field(default_factory=dict)


# {
#   "責務": {"TrainerContract": "学習器の共通インターフェース。reference_trainer.hpp の Trainer と同じ4操作を定める"},
#   "処理": ["train_epoch: 1epoch 学習し平均損失を返す", "predict: 特徴量から予測値を返す",
#           "save_state: 再開に必要な状態を返す", "restore_state: 状態を戻す"],
#   "補足": "実装は学習本体・Core に依存するため本モジュールには含めない（依存: 学習本体）。C++ 側の正本は REFERENCE_TRAINER_V1 を参照する"
# }
class TrainerContract(Protocol):
    # {
    #   "責務": {"train_epoch": "与えられた学習データで1epoch学習し、学習中の平均損失を返す"},
    #   "引数": {"samples": "学習sampleの配列（validate_sample を通ったもの）"},
    #   "戻り値": {"mean_loss": "平均損失"},
    #   "エラー": {"データが不正": "TrainerContractError"}
    # }
    def train_epoch(self, samples: list[Mapping[str, Any]]) -> float: ...

    # {
    #   "責務": {"predict": "特徴量から予測値を返す"},
    #   "引数": {"features": "入力特徴量"},
    #   "戻り値": {"prediction": "予測値"}
    # }
    def predict(self, features: list[float]) -> float: ...

    # {
    #   "責務": {"save_state": "再開に必要な状態を checkpoint 用の値にする"},
    #   "引数": {"metrics": "checkpoint に残す指標"},
    #   "戻り値": {"state": "checkpoint へ渡せる学習状態"}
    # }
    def save_state(self, metrics: Mapping[str, float]) -> dict[str, Any]: ...

    # {
    #   "責務": {"restore_state": "checkpoint の値から学習状態を戻す"},
    #   "引数": {"state": "load した学習状態"},
    #   "エラー": {"識別子の不一致・形式の不正": "ResumeMismatchError または TrainerContractError"}
    # }
    def restore_state(self, state: Mapping[str, Any]) -> None: ...


# {
#   "責務": {"_is_real": "値が有限の実数（bool を除く）かを判定する"},
#   "処理": ["bool を除外する", "int または float で有限かを見る"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "有限の実数なら true"}
# }
def _is_real(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


# {
#   "責務": {"_is_int": "値が整数（bool を除く）かを判定する"},
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "整数なら true"}
# }
def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"_is_nonempty_str": "値が空でない文字列かを判定する"},
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "空でない文字列なら true"}
# }
def _is_nonempty_str(value: Any) -> bool:
    return isinstance(value, str) and value.strip() != ""


# {
#   "責務": {"normalize_hyperparameters": "学習方式の既定値を埋め、数値の型を揃えた設定の辞書を返す"},
#   "処理": ["入力を複写する", "方式の既定値のうち未指定のものを埋める", "整数項目を int、他の数値を float にそろえる"],
#   "引数": {"family": "学習方式", "hyperparameters": "利用者が与えた設定"},
#   "戻り値": {"normalized": "既定値を埋めた設定の辞書"},
#   "補足": "例外は送出しない。不正な値は validate_spec で拒否する"
# }
def normalize_hyperparameters(family: Any, hyperparameters: Mapping[str, Any]) -> dict[str, Any]:
    out: dict[str, Any] = dict(hyperparameters)
    for key, value in FAMILY_DEFAULTS.get(family, {}).items():
        out.setdefault(key, value)
    for key, value in list(out.items()):
        if key in INT_HYPERPARAMETER_MINIMUM and _is_int(value):
            out[key] = int(value)
        elif _is_real(value) and key not in INT_HYPERPARAMETER_MINIMUM:
            out[key] = float(value)
        elif isinstance(value, (list, tuple)):
            out[key] = list(value)
    return out


# {
#   "責務": {"normalize_spec": "既定値を埋めた TrainerSpec を返す"},
#   "引数": {"spec": "利用者が与えた学習設定"},
#   "戻り値": {"normalized": "既定値を埋め、型を揃えた学習設定"}
# }
def normalize_spec(spec: TrainerSpec) -> TrainerSpec:
    return TrainerSpec(
        family=spec.family,
        seed=spec.seed,
        dataset_version=spec.dataset_version,
        hyperparameters=normalize_hyperparameters(spec.family, spec.hyperparameters),
    )


# {
#   "責務": {"_check_hyperparameter": "設定項目1つの型と範囲を検査する"},
#   "処理": ["整数項目は下限以上の int かを見る", "範囲つきの実数項目は範囲内かを見る", "task_ids は空でない文字列の重複なし配列かを見る", "その他は有限の数か空でない文字列かを見る"],
#   "引数": {"key": "項目名", "value": "値"},
#   "戻り値": {"problems": "問題の説明の配列（問題がなければ空）"}
# }
def _check_hyperparameter(key: str, value: Any) -> list[str]:
    path = f"hyperparameters.{key}"
    if key in INT_HYPERPARAMETER_MINIMUM:
        minimum = INT_HYPERPARAMETER_MINIMUM[key]
        if not _is_int(value) or value < minimum:
            return [f"{path}: {minimum} 以上の整数で指定してください"]
        return []
    if key in REAL_HYPERPARAMETER_RANGE:
        lower, lower_open, upper, upper_open = REAL_HYPERPARAMETER_RANGE[key]
        if not _is_real(value):
            return [f"{path}: 有限の数で指定してください"]
        if value <= lower if lower_open else value < lower:
            return [f"{path}: 範囲外です"]
        if upper is not None and (value >= upper if upper_open else value > upper):
            return [f"{path}: 範囲外です"]
        return []
    if key == "teacher_id":
        return [] if _is_nonempty_str(value) else [f"{path}: 空でない文字列で指定してください"]
    if key == "task_ids":
        if not isinstance(value, list) or not value:
            return [f"{path}: 1件以上の配列で指定してください"]
        if not all(_is_nonempty_str(item) for item in value):
            return [f"{path}: 空でない文字列の配列で指定してください"]
        if len(set(value)) != len(value):
            return [f"{path}: 重複しています"]
        return []
    if _is_real(value) or _is_nonempty_str(value):
        return []
    return [f"{path}: 有限の数または空でない文字列で指定してください"]


# {
#   "責務": {"validate_spec": "学習設定の全問題を配列で返す"},
#   "処理": ["方式が既知かを見る", "seed と dataset 版を見る", "既定値を埋めてから必須項目と各項目の範囲を見る"],
#   "引数": {"spec": "検査する学習設定"},
#   "戻り値": {"problems": "問題の説明の配列（問題がなければ空）"},
#   "副作用": "なし"
# }
def validate_spec(spec: TrainerSpec) -> list[str]:
    problems: list[str] = []
    if spec.family not in FAMILIES:
        problems.append(f"family: 未知の学習方式です: {spec.family}")
    if not _is_int(spec.seed) or spec.seed < 0:
        problems.append("seed: 0以上の整数で指定してください")
    if not _is_nonempty_str(spec.dataset_version):
        problems.append("dataset_version: 空でない文字列で指定してください")
    if not isinstance(spec.hyperparameters, Mapping):
        problems.append("hyperparameters: 辞書で指定してください")
        return problems
    normalized = normalize_hyperparameters(spec.family, spec.hyperparameters)
    for key in FAMILY_REQUIRED_HYPERPARAMETERS.get(spec.family, ()):
        if key not in normalized:
            problems.append(f"hyperparameters.{key}: 必須です")
    for key, value in normalized.items():
        problems.extend(_check_hyperparameter(str(key), value))
    return problems


# {
#   "責務": {"require_valid_spec": "学習設定が契約に合うことを確かめ、合わなければ例外にする"},
#   "引数": {"spec": "検査する学習設定"},
#   "エラー": {"問題がある": "TrainerContractError（最初の問題を含む）"}
# }
def require_valid_spec(spec: TrainerSpec) -> None:
    problems = validate_spec(spec)
    if problems:
        raise TrainerContractError(problems[0])


# {
#   "責務": {"config_hash": "学習設定の識別子を作る。checkpoint の training_config_hash に使う"},
#   "処理": ["設定を検査して既定値を埋める", "方式・種・dataset 版・設定を鍵順固定の JSON にする", "その JSON の SHA-256 を付けて返す"],
#   "引数": {"spec": "学習設定"},
#   "戻り値": {"config_hash": "trainer_family/<方式>/sha256=<16進数>の形式の識別子"},
#   "エラー": {"設定が不正": "TrainerContractError"}
# }
def config_hash(spec: TrainerSpec) -> str:
    require_valid_spec(spec)
    normalized = normalize_spec(spec)
    body = {
        "family": normalized.family,
        "seed": normalized.seed,
        "dataset_version": normalized.dataset_version,
        "hyperparameters": normalized.hyperparameters,
    }
    payload = json.dumps(body, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    digest = hashlib.sha256(payload.encode("utf-8")).hexdigest()
    return f"trainer_family/{normalized.family}/sha256={digest}"


# {
#   "責務": {"check_resume": "保存された識別子と dataset 版が現在の設定と一致するかを確かめる"},
#   "処理": ["config_hash を作って saved_config_hash と比べる", "dataset 版を比べる"],
#   "引数": {"spec": "再開しようとする学習設定", "saved_config_hash": "checkpoint の識別子", "saved_dataset_version": "checkpoint の dataset 版"},
#   "戻り値": {},
#   "エラー": {"一致しない": "ResumeMismatchError"},
#   "副作用": "なし"
# }
def check_resume(spec: TrainerSpec, saved_config_hash: str, saved_dataset_version: str) -> None:
    if config_hash(spec) != saved_config_hash:
        raise ResumeMismatchError("training_config_hash が一致しないため再開できません")
    if spec.dataset_version != saved_dataset_version:
        raise ResumeMismatchError("dataset_version が一致しないため再開できません")


# {
#   "責務": {"_check_policy": "方策の教師値（手ごとの確率）の形と合計を検査する"},
#   "処理": ["空でない辞書かを見る", "手の鍵と確率（0以上の有限値）を見る", "合計が1（誤差1e-9以内）かを見る"],
#   "引数": {"policy": "手から確率への辞書", "path": "問題を示す項目パス"},
#   "戻り値": {"problems": "問題の説明の配列"}
# }
def _check_policy(policy: Any, path: str) -> list[str]:
    if not isinstance(policy, Mapping) or not policy:
        return [f"{path}: 空でない辞書で指定してください"]
    problems: list[str] = []
    total = 0.0
    for move, probability in policy.items():
        if not _is_nonempty_str(move):
            problems.append(f"{path}: 手の鍵は空でない文字列です")
        if not _is_real(probability) or probability < 0:
            problems.append(f"{path}.{move}: 0以上の有限値で指定してください")
        else:
            total += probability
    if not problems and abs(total - 1.0) > 1e-9:
        problems.append(f"{path}: 確率の合計が1ではありません")
    return problems


# {
#   "責務": {"_check_teacher_target": "教師値の辞書を検査する。観測行動は含めない"},
#   "処理": ["鍵が TARGET_KINDS の部分集合かを見る（観測行動の混入を拒否）", "種類ごとに値の範囲を見る"],
#   "引数": {"target": "teacher_target の辞書"},
#   "戻り値": {"problems": "問題の説明の配列"}
# }
def _check_teacher_target(target: Any) -> list[str]:
    if not isinstance(target, Mapping) or not target:
        return ["teacher_target: 1件以上の教師値を持つ辞書で指定してください"]
    problems: list[str] = []
    for kind in target:
        if kind not in TARGET_KINDS:
            problems.append(f"teacher_target.{kind}: 未知の教師値の種類です（観測行動は含めません）")
    for kind, value in target.items():
        if kind == "policy":
            problems.extend(_check_policy(value, "teacher_target.policy"))
        elif kind in ("value", "action_value"):
            if not _is_real(value) or not -1.0 <= value <= 1.0:
                problems.append(f"teacher_target.{kind}: -1以上1以下の有限値で指定してください")
        elif kind == "advantage":
            if not _is_real(value):
                problems.append("teacher_target.advantage: 有限の数で指定してください")
    return problems


# {
#   "責務": {"validate_sample": "学習sampleの全問題を配列で返す。学習方式を渡すと方式ごとの必要項目も検査する"},
#   "処理": ["辞書と項目の過不足を見る", "観測行動・教師値・生成元・信頼度・relabel 履歴・provenance を種類ごとに見る", "方式が与えられれば必要な教師値・生成元・task_id を見る"],
#   "引数": {"sample": "検査する学習sample", "family": "学習方式（省略可）"},
#   "戻り値": {"problems": "問題の説明の配列（問題がなければ空）"},
#   "副作用": "なし"
# }
def validate_sample(sample: Any, family: str | None = None) -> list[str]:
    if not isinstance(sample, Mapping):
        return ["sample: 辞書で指定してください"]
    problems: list[str] = []
    keys = set(sample.keys())
    for key in sorted(REQUIRED_SAMPLE_KEYS - keys):
        problems.append(f"sample.{key}: 必須項目がありません")
    for key in sorted(keys - REQUIRED_SAMPLE_KEYS - OPTIONAL_SAMPLE_KEYS, key=str):
        problems.append(f"sample.{key}: 許可されていない項目です")
    if "sample_id" in sample and not _is_nonempty_str(sample["sample_id"]):
        problems.append("sample_id: 空でない文字列で指定してください")
    # 観測行動は move_usi だけを持つ。教師値の辞書とは別の項目にする。
    if "observed_action" in sample:
        action = sample["observed_action"]
        if not isinstance(action, Mapping) or set(action.keys()) != {"move_usi"}:
            problems.append("observed_action: move_usi だけを持つ辞書で指定してください")
        elif not _is_nonempty_str(action["move_usi"]):
            problems.append("observed_action.move_usi: 空でない文字列で指定してください")
    if "teacher_target" in sample:
        problems.extend(_check_teacher_target(sample["teacher_target"]))
    if "source" in sample:
        problems.extend(_check_source(sample["source"]))
    if "confidence" in sample:
        confidence = sample["confidence"]
        if not _is_real(confidence) or not 0.0 <= confidence <= 1.0:
            problems.append("confidence: 0以上1以下の有限値で指定してください")
    if "relabel_history" in sample:
        problems.extend(_check_relabel_history(sample["relabel_history"]))
    if "provenance" in sample:
        problems.extend(_check_provenance(sample["provenance"]))
    if "task_id" in sample and not _is_nonempty_str(sample["task_id"]):
        problems.append("task_id: 空でない文字列で指定してください")
    if family is not None:
        problems.extend(_check_sample_for_family(sample, family))
    return problems


# {
#   "責務": {"_check_source": "生成元の辞書を検査する"},
#   "処理": ["項目と種類（SOURCE_TYPES）を見る", "id と強さ（0以上1以下の有限値）を見る"],
#   "引数": {"source": "source の辞書"},
#   "戻り値": {"problems": "問題の説明の配列"}
# }
def _check_source(source: Any) -> list[str]:
    if not isinstance(source, Mapping) or set(source.keys()) != {"type", "id", "strength"}:
        return ["source: type・id・strength を持つ辞書で指定してください"]
    problems: list[str] = []
    if source["type"] not in SOURCE_TYPES:
        problems.append(f"source.type: 未知の生成元です: {source['type']}")
    if not _is_nonempty_str(source["id"]):
        problems.append("source.id: 空でない文字列で指定してください")
    strength = source["strength"]
    if not _is_real(strength) or not 0.0 <= strength <= 1.0:
        problems.append("source.strength: 0以上1以下の有限値で指定してください")
    return problems


# {
#   "責務": {"_check_relabel_history": "relabel の履歴（手順名と版の配列）を検査する"},
#   "処理": ["配列かを見る", "各要素が method と version だけを持つかを見る", "version が1以上の整数かを見る"],
#   "引数": {"history": "relabel_history の配列"},
#   "戻り値": {"problems": "問題の説明の配列"},
#   "補足": "順序は意味を持つため並べ替えない"
# }
def _check_relabel_history(history: Any) -> list[str]:
    if not isinstance(history, list):
        return ["relabel_history: 配列で指定してください"]
    problems: list[str] = []
    for index, entry in enumerate(history):
        path = f"relabel_history[{index}]"
        if not isinstance(entry, Mapping) or set(entry.keys()) != {"method", "version"}:
            problems.append(f"{path}: method と version を持つ辞書で指定してください")
            continue
        if not _is_nonempty_str(entry["method"]):
            problems.append(f"{path}.method: 空でない文字列で指定してください")
        if not _is_int(entry["version"]) or entry["version"] < 1:
            problems.append(f"{path}.version: 1以上の整数で指定してください")
    return problems


# {
#   "責務": {"_check_provenance": "dataset の出所（版と元の識別子）を検査する"},
#   "処理": ["dataset_version と source_id が空でない文字列かを見る"],
#   "引数": {"provenance": "provenance の辞書"},
#   "戻り値": {"problems": "問題の説明の配列"}
# }
def _check_provenance(provenance: Any) -> list[str]:
    if not isinstance(provenance, Mapping) or set(provenance.keys()) != {"dataset_version", "source_id"}:
        return ["provenance: dataset_version と source_id を持つ辞書で指定してください"]
    problems: list[str] = []
    for key in ("dataset_version", "source_id"):
        if not _is_nonempty_str(provenance[key]):
            problems.append(f"provenance.{key}: 空でない文字列で指定してください")
    return problems


# {
#   "責務": {"_check_sample_for_family": "学習方式が必要とする教師値・生成元・task_id を sample が持つかを検査する"},
#   "処理": ["方式が既知かを見る", "必要な教師値の種類が teacher_target にあるかを見る", "生成元の制限があれば見る", "multi_task は task_id を要求する"],
#   "引数": {"sample": "学習sample", "family": "学習方式"},
#   "戻り値": {"problems": "問題の説明の配列"}
# }
def _check_sample_for_family(sample: Mapping[str, Any], family: str) -> list[str]:
    if family not in FAMILIES:
        return [f"family: 未知の学習方式です: {family}"]
    problems: list[str] = []
    target = sample.get("teacher_target")
    if isinstance(target, Mapping):
        for kind in sorted(FAMILY_TARGETS[family] - set(target.keys())):
            problems.append(f"teacher_target.{kind}: 学習方式 {family} に必要です")
    source = sample.get("source")
    allowed = FAMILY_SOURCES.get(family)
    if allowed is not None and isinstance(source, Mapping) and source.get("type") not in allowed:
        problems.append(f"source.type: 学習方式 {family} では {', '.join(sorted(allowed))} のみ使えます")
    if family == "multi_task" and not _is_nonempty_str(sample.get("task_id")):
        problems.append("task_id: multi_task では必要です")
    return problems


# {
#   "責務": {"require_valid_sample": "学習sampleが契約に合うことを確かめ、合わなければ例外にする"},
#   "引数": {"sample": "学習sample", "family": "学習方式（省略可）"},
#   "エラー": {"問題がある": "TrainerContractError（全問題を改行で連結）"}
# }
def require_valid_sample(sample: Any, family: str | None = None) -> None:
    problems = validate_sample(sample, family)
    if problems:
        raise TrainerContractError("\n".join(problems))


# {
#   "責務": {"sample_weight": "学習sampleの重みを、生成元の強さと信頼度の積として返す"},
#   "処理": ["sample を検査する", "source.strength と confidence を掛ける（0以上1以下）"],
#   "引数": {"sample": "学習sample"},
#   "戻り値": {"weight": "0以上1以下の重み"},
#   "エラー": {"sample が不正": "TrainerContractError"},
#   "補足": "relabel は重みを変えない。履歴は provenance として残すだけにする"
# }
def sample_weight(sample: Mapping[str, Any]) -> float:
    require_valid_sample(sample)
    return float(sample["source"]["strength"]) * float(sample["confidence"])


# {
#   "責務": {"n_step_return": "n-step の割引収益を返す（G = r0 + γ r1 + ... + γ^(n-1) r(n-1) + γ^n V）"},
#   "処理": ["報酬と割引率を検査する", "末尾の bootstrap 値から逆順に r + γG を積む"],
#   "引数": {"rewards": "報酬の配列（1件以上、有限値）", "bootstrap_value": "末尾の状態の価値（有限値）", "discount": "割引率（0より大きく1以下）"},
#   "戻り値": {"return": "n-step の収益"},
#   "エラー": {"引数が不正": "TrainerContractError"}
# }
def n_step_return(rewards: Sequence[float], bootstrap_value: float, discount: float) -> float:
    _check_return_inputs(rewards, discount)
    if not _is_real(bootstrap_value):
        raise TrainerContractError("bootstrap_value: 有限の数で指定してください")
    value = float(bootstrap_value)
    for reward in reversed(rewards):
        value = float(reward) + discount * value
    return value


# {
#   "責務": {"lambda_return": "各時刻の λ-return（TD(λ) の教師値）を時刻順の配列で返す"},
#   "処理": ["入力を検査する", "末尾から G_t = r_t + γ((1-λ)V_{t+1} + λG_{t+1}) を求める", "G_n は末尾の V として始める"],
#   "引数": {"rewards": "報酬の配列（1件以上、有限値）", "values": "values[t] = V(s_{t+1}) の配列。末尾が bootstrap（rewards と同じ長さ）", "discount": "割引率（0より大きく1以下）", "trace_decay": "trace 減衰 λ（0以上1以下）"},
#   "戻り値": {"returns": "時刻 0 から n-1 の λ-return"},
#   "エラー": {"引数が不正": "TrainerContractError"},
#   "補足": "λ=0 は1段 TD、λ=1 は n-step と一致する"
# }
def lambda_return(
    rewards: Sequence[float],
    values: Sequence[float],
    discount: float,
    trace_decay: float,
) -> list[float]:
    _check_return_inputs(rewards, discount)
    if len(values) != len(rewards) or not all(_is_real(v) for v in values):
        raise TrainerContractError("values: rewards と同じ長さの有限値の配列で指定してください")
    if not _is_real(trace_decay) or not 0.0 <= trace_decay <= 1.0:
        raise TrainerContractError("trace_decay: 0以上1以下の有限値で指定してください")
    count = len(rewards)
    returns = [0.0] * count
    following = float(values[-1])
    for t in range(count - 1, -1, -1):
        blended = (1.0 - trace_decay) * float(values[t]) + trace_decay * following
        following = float(rewards[t]) + discount * blended
        returns[t] = following
    return returns


# {
#   "責務": {"_check_return_inputs": "収益の計算に共通の入力（報酬・割引率）を検査する"},
#   "処理": ["報酬が1件以上の有限値か見る", "割引率が0より大きく1以下の有限値か見る"],
#   "引数": {"rewards": "報酬の配列", "discount": "割引率"},
#   "戻り値": {},
#   "エラー": {"不正": "TrainerContractError"}
# }
def _check_return_inputs(rewards: Sequence[float], discount: float) -> None:
    if len(rewards) == 0 or not all(_is_real(r) for r in rewards):
        raise TrainerContractError("rewards: 1件以上の有限値の配列で指定してください")
    if not _is_real(discount) or not 0.0 < discount <= 1.0:
        raise TrainerContractError("discount: 0より大きく1以下の有限値で指定してください")


# {
#   "責務": {"advantage_weight": "優位性から AWR（advantage-weighted）の重み exp(A/β) を上限つきで返す"},
#   "処理": ["β と上限を検査する", "A/β が log(上限) 以上なら上限を返す（オーバーフローを避ける）", "それ以外は exp(A/β) を返す"],
#   "引数": {"advantage": "優位性 A（有限値）", "beta": "温度 β（0より大きい有限値）", "max_weight": "重みの上限（0より大きい有限値）"},
#   "戻り値": {"weight": "0以上上限以下の重み（極端に小さい A では浮動小数の下限で0になる）"},
#   "エラー": {"引数が不正": "TrainerContractError"}
# }
def advantage_weight(advantage: float, beta: float, max_weight: float) -> float:
    if not _is_real(advantage):
        raise TrainerContractError("advantage: 有限の数で指定してください")
    if not _is_real(beta) or beta <= 0:
        raise TrainerContractError("beta: 0より大きい有限値で指定してください")
    if not _is_real(max_weight) or max_weight <= 0:
        raise TrainerContractError("max_weight: 0より大きい有限値で指定してください")
    exponent = advantage / beta
    if exponent >= math.log(max_weight):
        return float(max_weight)
    return math.exp(exponent)
