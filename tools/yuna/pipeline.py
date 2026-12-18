"""ユナの学習パイプライン: 自分のリーグの対局だけを使い、教師 target から生徒を蒸留し、漏洩検査を通す（Issue #316）。

データは「自分のリーグ由来」（provenance が yuna_league:<自分の ID>）だけを使います。
教師との差（不一致）を難易度とし、生徒の能力に合わない target は易しい段から外し、
中間教師（温度を上げた方策との混合）で段階的に本教師へ近づけます。
隠し情報を持つゲームでは信念 target に置き換えます（将棋は完全情報のため既定では使わない）。
"""

from __future__ import annotations

import dataclasses
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Sequence, Tuple

import numpy as np

from privileged_distill.ablation import AblationCase, AblationRow, run_ablation
from privileged_distill.curriculum import assistant_mix, capacity_mask, progressive_masks, temperature_schedule
from privileged_distill.dataset import TeacherSample, write_student_shard
from privileged_distill.distill import DistillConfig, DistillStage, evaluate_kl, train_student
from privileged_distill.firewall import Schema
from privileged_distill.leakage import LeakageResult, run_leakage_ci
from privileged_distill.student import student_fn
from privileged_distill.teacher import RichTarget, soften

from .config import yuna_schema

LEAGUE_PREFIX = "yuna_league:"
# 生徒が扱える難易度の上限（教師の不一致の閾値。仮の値、#316 実測後に定義）
DEFAULT_CAPACITY = 0.5
# 中間教師の混合の重み（本教師の重み。仮の値、#316 実測後に定義）
DEFAULT_ASSISTANT_ALPHA = 0.5
# 中間教師の温度の初期値と減衰（仮の値、#316 実測後に定義）
ASSISTANT_T0 = 2.0
ASSISTANT_DECAY = 0.5
# 漏洩検査に使う先頭のサンプル数（検査は生徒を全件に流すため、件数を抑える。仮の値、#316 実測後に定義）
DEFAULT_LEAKAGE_SAMPLES = 64


# {
#   "責務": {"select_own_league": "自分のリーグ由来のサンプルだけを選ぶ（他個体の棋譜を除く）"},
#   "処理": ["provenance が yuna_league:<自分の ID> のものだけを残し、除いた件数を数える"],
#   "引数": {"samples": "TeacherSample の列", "own_league_id": "自分のリーグの ID"},
#   "戻り値": {"own": "自分のリーグのサンプル", "excluded": "除いた件数"}
# }
def select_own_league(samples: Sequence[TeacherSample], own_league_id: str) -> Tuple[List[TeacherSample], int]:
    wanted = LEAGUE_PREFIX + own_league_id
    own = [s for s in samples if s.metadata.get("provenance") == wanted]
    return own, len(samples) - len(own)


# {
#   "責務": {"to_observation": "サンプルを漏洩検査用の観測値の辞書にする（生徒項目と特権項目を全て含む）"},
#   "処理": ["deploy・privileged を 1 つの辞書にし、game_result などの特権値も含める"],
#   "引数": {"sample": "TeacherSample"},
#   "戻り値": {"raw": "観測値の辞書"}
# }
def to_observation(sample: TeacherSample) -> Dict[str, Any]:
    raw: Dict[str, Any] = {k: np.asarray(v, dtype=np.float32) for k, v in sample.deploy.items()}
    for key, value in sample.privileged.items():
        raw[key] = np.asarray(value)
    return raw


# {
#   "責務": {"assistant_targets": "中間教師（温度を上げた方策）と本教師を混ぜた target に置き換える"},
#   "処理": ["段 0 の温度で中間方策を作り、assistant_mix で本教師と混ぜる", "価値と他の項目は変えない"],
#   "引数": {"samples": "TeacherSample の列", "alpha": "本教師の重み（0 から 1）"},
#   "戻り値": {"samples": "置き換えた TeacherSample の列"}
# }
def assistant_targets(samples: Sequence[TeacherSample], alpha: float) -> List[TeacherSample]:
    out: List[TeacherSample] = []
    temperature = temperature_schedule(ASSISTANT_T0, 0, ASSISTANT_DECAY)
    for s in samples:
        assistant = soften(s.target.soft_policy, temperature)
        mixed = assistant_mix(assistant, s.target.soft_policy, alpha)
        target: RichTarget = dataclasses.replace(s.target, soft_policy=mixed)
        out.append(dataclasses.replace(s, target=target))
    return out


# {
#   "責務": {"run_yuna_training": "自分のリーグの対局から生徒を蒸留し、学習後に漏洩検査を行って結果をまとめる"},
#   "処理": [
#     "自分のリーグのサンプルだけを選ぶ（他個体の棋譜は除外して件数を記録する）",
#     "信念 target の関数があれば、教師 target をそれに置き換える（隠し情報のあるゲーム向け）",
#     "教師の不一致を難易度とし、容量を超える行は易しい段から外す（capacity-aware filtering）",
#     "易しい段は中間教師との混合 target を使い、全体の段は本教師の target を使う（段階学習）",
#     "段階学習（易しい段 → 全体）を train_student で行い、学習後に漏洩検査を実行する"
#   ],
#   "引数": {
#     "samples": "TeacherSample の列", "own_league_id": "自分のリーグの ID", "work_dir": "作業場所",
#     "config": "DistillConfig", "epochs_easy": "易しい段のエポック数", "epochs_all": "全体の段のエポック数",
#     "requested_device": "auto・cpu・gpu", "schema": "省略時は yuna_schema()",
#     "capacity": "生徒の容量（難易度の上限、既定は仮の値 #316）", "assistant_alpha": "中間教師の混合の重み",
#     "belief_fn": "TeacherSample を受けて信念 target を返す関数（省略時は教師 target をそのまま使う）",
#     "leakage_samples": "漏洩検査に使う先頭のサンプル数（既定は仮の値 #316）"
#   },
#   "戻り値": {"report": "学習結果・除外件数・漏洩検査の結果を含む辞書"},
#   "副作用": ["work_dir に shard とチェックポイントを書く"],
#   "エラー": {"ValueError": "自分のリーグのサンプルが無い"}
# }
def run_yuna_training(
    samples: Sequence[TeacherSample],
    own_league_id: str,
    work_dir: Path,
    config: DistillConfig,
    epochs_easy: int,
    epochs_all: int,
    requested_device: Optional[str] = None,
    schema: Optional[Schema] = None,
    capacity: float = DEFAULT_CAPACITY,
    assistant_alpha: float = DEFAULT_ASSISTANT_ALPHA,
    belief_fn: Optional[Callable[[TeacherSample], RichTarget]] = None,
    leakage_samples: int = DEFAULT_LEAKAGE_SAMPLES,
) -> Dict[str, Any]:
    schema = schema or yuna_schema()
    own, excluded = select_own_league(samples, own_league_id)
    if not own:
        raise ValueError("自分のリーグのサンプルがありません")
    for s in own:
        s.validate(schema)
    if belief_fn is not None:
        own = [dataclasses.replace(s, target=belief_fn(s)) for s in own]
    difficulty = np.array([s.target.teacher_disagreement for s in own], dtype=np.float64)
    progressive, _ = progressive_masks(difficulty, 2)
    within_capacity = capacity_mask(difficulty, capacity)
    easy_mask = progressive & within_capacity
    over_capacity = int((~within_capacity).sum())
    easy_rows = assistant_targets([s for s, m in zip(own, easy_mask) if m], assistant_alpha)
    work = Path(work_dir)
    stages: List[DistillStage] = []
    shard_paths: List[Path] = []
    if easy_rows:
        easy_path, _ = write_student_shard(easy_rows, schema, work / "shards" / "easy.npz", source="yuna_league")
        stages.append(DistillStage("easy", epochs_easy, (easy_path,)))
        shard_paths.append(easy_path)
    all_path, _ = write_student_shard(own, schema, work / "shards" / "all.npz", source="yuna_league")
    stages.append(DistillStage("all", epochs_all, (all_path,)))
    shard_paths.append(all_path)
    stages = [s for s in stages if s.epochs > 0]
    result = train_student(config, stages, requested_device=requested_device, ckpt_dir=work / "ckpt")
    student = student_fn(result["model"])
    probe = own[: max(1, leakage_samples)]
    leakage: List[LeakageResult] = run_leakage_ci(
        student,
        schema,
        [to_observation(s) for s in probe],
        metadata_samples=[s.metadata for s in probe],
    )
    return {
        "own_league_id": own_league_id,
        "own_rows": len(own),
        "excluded_foreign_rows": excluded,
        "easy_rows": len(easy_rows),
        "over_capacity_rows": over_capacity,
        "capacity": capacity,
        "device": result["device"],
        "history": result["history"],
        "params_digest": result["params_digest"],
        "policy_kl_own": evaluate_kl(result["model"], shard_paths),
        "leakage": [{"check": r.check, "passed": r.passed, "detail": r.detail} for r in leakage],
        "model": result["model"],
    }


# {
#   "責務": {"run_yuna_ablation": "特権の条件ごとに教師 target を作り、強さと計算量を並べる（ユナの ablation の入口）"},
#   "処理": ["隠し項目の名前と条件を受け、run_ablation に渡す", "強さは呼出し側の評価関数（対局の結果など）で測る"],
#   "引数": {"cases": "AblationCase の列", "experts": "専門家の辞書", "states": "完全な状態の列", "hidden_keys": "隠し情報の項目名", "evaluate": "targets を受けて強さを返す関数"},
#   "戻り値": {"rows": "AblationRow の列"}
# }
def run_yuna_ablation(
    cases: Sequence[AblationCase],
    experts: Dict[str, Any],
    states: Sequence[Dict[str, Any]],
    hidden_keys: Sequence[str],
    evaluate: Callable[[AblationCase, List[RichTarget]], float],
) -> List[AblationRow]:
    return run_ablation(cases, experts, states, hidden_keys, evaluate)


__all__ = [
    "LEAGUE_PREFIX",
    "DEFAULT_CAPACITY",
    "select_own_league",
    "to_observation",
    "assistant_targets",
    "run_yuna_training",
    "run_yuna_ablation",
    "run_yuna_cycles",
]


# {
#   "責務": {"run_yuna_cycles": "自分のリーグの対局を世代ごとに受け取り、蒸留を世代ごとに繰り返す（リーグ学習の反復）"},
#   "処理": [
#     "世代ごとに供給関数から新しい教師サンプルを受け、累積する",
#     "累積した全体から自分のリーグの分だけを選んで学習する（他個体の棋譜は除外）",
#     "世代ごとに報告を残す"
#   ],
#   "引数": {
#     "league_source": "世代番号を受けて TeacherSample の列を返す関数",
#     "cycles": "世代数（1 以上）", "own_league_id": "自分のリーグの ID", "work_root": "作業場所",
#     "config": "DistillConfig", "epochs_easy": "易しい段のエポック数", "epochs_all": "全体の段のエポック数",
#     "requested_device": "auto・cpu・gpu"
#   },
#   "戻り値": {"reports": "世代ごとの run_yuna_training の報告の列"},
#   "副作用": ["work_root の下に世代ごとの作業場所を作る"],
#   "エラー": {"ValueError": "世代数が 1 未満"}
# }
def run_yuna_cycles(
    league_source: Callable[[int], Sequence[TeacherSample]],
    cycles: int,
    own_league_id: str,
    work_root: Path,
    config: DistillConfig,
    epochs_easy: int,
    epochs_all: int,
    requested_device: Optional[str] = None,
) -> List[Dict[str, Any]]:
    if cycles < 1:
        raise ValueError("世代数は 1 以上です")
    accumulated: List[TeacherSample] = []
    reports: List[Dict[str, Any]] = []
    for cycle in range(cycles):
        accumulated.extend(league_source(cycle))
        report = run_yuna_training(
            accumulated,
            own_league_id,
            Path(work_root) / f"cycle{cycle:03d}",
            config,
            epochs_easy,
            epochs_all,
            requested_device=requested_device,
        )
        report["cycle"] = cycle
        reports.append(report)
    return reports
