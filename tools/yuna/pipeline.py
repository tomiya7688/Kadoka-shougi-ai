"""ユナの学習パイプライン: 自分のリーグの対局だけを使い、教師 target から生徒を蒸留し、漏洩検査を通す（Issue #316）。

データは「自分のリーグ由来」（provenance が yuna_league:<自分の ID>）だけを使います。
他個体の棋譜は与えず、学習は易しい段（教師との差が小さい局面）から全体へ進めます。
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable, Dict, List, Sequence, Tuple

import numpy as np

from privileged_distill.curriculum import progressive_masks
from privileged_distill.dataset import TeacherSample, write_student_shard
from privileged_distill.distill import DistillConfig, DistillStage, train_student
from privileged_distill.leakage import LeakageResult, run_leakage_ci
from privileged_distill.student import student_fn
from privileged_distill.firewall import Schema

from .config import yuna_schema

LEAGUE_PREFIX = "yuna_league:"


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
#   "責務": {"run_yuna_training": "自分のリーグの対局から生徒を蒸留し、学習後に漏洩検査を行って結果をまとめる"},
#   "処理": [
#     "自分のリーグのサンプルだけを選ぶ（他個体の棋譜は除外して件数を記録する）",
#     "教師の不一致を難易度として易しい段と全体の段に分け、shard を書く",
#     "段階学習（易しい段 → 全体）を train_student で行う",
#     "学習後の生徒に対して漏洩検査を実行する"
#   ],
#   "引数": {
#     "samples": "TeacherSample の列", "own_league_id": "自分のリーグの ID", "work_dir": "作業場所",
#     "config": "DistillConfig", "epochs_easy": "易しい段のエポック数", "epochs_all": "全体の段のエポック数",
#     "requested_device": "auto・cpu・gpu", "schema": "省略時は yuna_schema()"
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
    requested_device: str | None = None,
    schema: Schema | None = None,
) -> Dict[str, Any]:
    schema = schema or yuna_schema()
    own, excluded = select_own_league(samples, own_league_id)
    if not own:
        raise ValueError("自分のリーグのサンプルがありません")
    for s in own:
        s.validate(schema)
    difficulty = np.array([s.target.teacher_disagreement for s in own], dtype=np.float64)
    easy_mask, all_mask = progressive_masks(difficulty, 2)
    work = Path(work_dir)
    easy_rows = [s for s, m in zip(own, easy_mask) if m]
    easy_path, _ = write_student_shard(easy_rows, schema, work / "shards" / "easy.npz", source="yuna_league")
    all_path, _ = write_student_shard(own, schema, work / "shards" / "all.npz", source="yuna_league")
    stages = [
        DistillStage("easy", epochs_easy, (easy_path,)),
        DistillStage("all", epochs_all, (all_path,)),
    ]
    stages = [s for s in stages if s.epochs > 0]
    result = train_student(config, stages, requested_device=requested_device, ckpt_dir=work / "ckpt")
    student = student_fn(result["model"])
    leakage: List[LeakageResult] = run_leakage_ci(
        student,
        schema,
        [to_observation(s) for s in own],
        metadata_samples=[s.metadata for s in own],
    )
    report = {
        "own_league_id": own_league_id,
        "own_rows": len(own),
        "excluded_foreign_rows": excluded,
        "easy_rows": len(easy_rows),
        "device": result["device"],
        "history": result["history"],
        "params_digest": result["params_digest"],
        "leakage": [{"check": r.check, "passed": r.passed, "detail": r.detail} for r in leakage],
        "model": result["model"],
    }
    return report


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
    requested_device: str | None = None,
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


__all__ = ["LEAGUE_PREFIX", "select_own_league", "to_observation", "run_yuna_training", "run_yuna_cycles"]
