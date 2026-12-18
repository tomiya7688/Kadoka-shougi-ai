"""visibility-aware dataset schema: 生徒入力・特権入力・target・metadata を物理的に分けて保存する（Issue #316）。

TeacherSample は 4 つの領域を持ちます。生徒の学習 shard へは deploy と target だけを書き、
特権入力と metadata（出所・教師 ID など）は shard に入りません。
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, Iterable, List, Mapping, Sequence

import numpy as np

from .firewall import DeployInput, FirewallViolation, Schema, Visibility
from .teacher import RichTarget, distill_weight

REQUIRED_METADATA = (
    "privilege_schema_version",
    "teacher_id",
    "teacher_compute",
    "provenance",
    "original_teacher",
    "relabel_teacher",
    "relabel_version",
    "relabel_timestamp",
)


# {
#   "責務": {"TeacherSample": "教師用サンプル（deploy・特権・target・metadata の 4 領域）"},
#   "処理": ["領域ごとに分けて保持し、validate で schema との整合を検査する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {
#     "deploy": "DEPLOY_VISIBLE の観測値",
#     "privileged": "特権側の観測値（生徒へ渡さない）",
#     "target": "教師の RichTarget",
#     "metadata": "出所・教師 ID・再解析の版など（REQUIRED_METADATA を全て持つ）"
#   }
# }
@dataclass
class TeacherSample:
    deploy: Dict[str, Any]
    privileged: Dict[str, Any]
    target: RichTarget
    metadata: Dict[str, Any] = field(default_factory=dict)

    # {
    #   "責務": {"validate": "schema と領域の対応、metadata の必須項目を検査する"},
    #   "処理": [
    #     "deploy は DEPLOY_VISIBLE だけ、privileged は特権項目だけであることを確かめる",
    #     "metadata の必須項目を確かめる"
    #   ],
    #   "引数": {"schema": "schema"},
    #   "戻り値": {},
    #   "エラー": {"FirewallViolation": "領域と可視性が対応しない、または metadata が欠ける"}
    # }
    def validate(self, schema: Schema) -> None:
        deploy_names = set(schema.deploy_names())
        for key in self.deploy:
            if key not in deploy_names:
                raise FirewallViolation(f"deploy 領域に非生徒項目があります: {key}")
        if deploy_names - set(self.deploy):
            raise FirewallViolation("deploy 領域に不足項目があります")
        for key in self.privileged:
            if schema.visibility_of(key) is Visibility.DEPLOY_VISIBLE:
                raise FirewallViolation(f"privileged 領域に生徒項目があります: {key}")
        missing = [k for k in REQUIRED_METADATA if k not in self.metadata]
        if missing:
            raise FirewallViolation(f"metadata が不足しています: {missing}")
        if self.metadata["privilege_schema_version"] != schema.version:
            raise FirewallViolation("privilege_schema_version が schema の版と一致しません")

    # {
    #   "責務": {"to_record": "JSON Lines に書ける辞書にする"},
    #   "処理": ["配列をリストにし、target を辞書にする"],
    #   "引数": {},
    #   "戻り値": {"record": "辞書"}
    # }
    def to_record(self) -> Dict[str, Any]:
        return {
            "deploy": {k: np.asarray(v).tolist() for k, v in self.deploy.items()},
            "privileged": {k: np.asarray(v).tolist() for k, v in self.privileged.items()},
            "target": self.target.to_record(),
            "metadata": dict(self.metadata),
        }

    # {
    #   "責務": {"from_record": "to_record の辞書から TeacherSample を戻す"},
    #   "処理": ["列を配列にし、target を RichTarget に戻す"],
    #   "引数": {"record": "辞書"},
    #   "戻り値": {"sample": "TeacherSample"}
    # }
    @classmethod
    def from_record(cls, record: Mapping[str, Any]) -> "TeacherSample":
        return cls(
            deploy={k: np.asarray(v, dtype=np.float32) for k, v in record["deploy"].items()},
            privileged={k: np.asarray(v) for k, v in record["privileged"].items()},
            target=RichTarget.from_record(record["target"]),
            metadata=dict(record["metadata"]),
        )


# {
#   "責務": {"make_metadata": "必須 metadata を作る（再解析の provenance を含む）"},
#   "処理": ["REQUIRED_METADATA の全キーを埋める。再解析でない時は relabel を元と同じにする"],
#   "引数": {"schema_version": "schema の版", "teacher_id": "教師 ID", "teacher_compute": "教師の計算量", "provenance": "出所の記録", "relabel_version": "再解析の版", "relabel_timestamp": "再解析の時刻"},
#   "戻り値": {"metadata": "辞書"}
# }
def make_metadata(
    schema_version: str,
    teacher_id: str,
    teacher_compute: float,
    provenance: str,
    relabel_version: str = "original",
    relabel_timestamp: str = "",
) -> Dict[str, Any]:
    return {
        "privilege_schema_version": schema_version,
        "teacher_id": teacher_id,
        "teacher_compute": float(teacher_compute),
        "provenance": provenance,
        "original_teacher": teacher_id,
        "relabel_teacher": teacher_id,
        "relabel_version": relabel_version,
        "relabel_timestamp": relabel_timestamp,
    }


# {
#   "責務": {"export_deploy_dataset": "生徒用の deploy 専用データ（特権・metadata を含まない）を作る"},
#   "処理": ["各サンプルを検査し、deploy と target の値だけを残す"],
#   "引数": {"samples": "TeacherSample の列", "schema": "schema"},
#   "戻り値": {"rows": "deploy と target だけの辞書の列"},
#   "エラー": {"FirewallViolation": "検査に失敗したサンプルがある"}
# }
def export_deploy_dataset(samples: Iterable[TeacherSample], schema: Schema) -> List[Dict[str, Any]]:
    rows: List[Dict[str, Any]] = []
    for sample in samples:
        sample.validate(schema)
        DeployInput.from_mapping(schema, sample.deploy)
        rows.append({"deploy": {k: np.asarray(v).tolist() for k, v in sample.deploy.items()}, "target": sample.target.to_record()})
    return rows


# {
#   "責務": {"write_student_shard": "生徒の学習 shard（npz）を書く。特権・metadata は入れない"},
#   "処理": [
#     "DeployInput で入力ベクトルを作る",
#     "soft policy・価値・学習重み・不確実性 target・自己対局結果を配列にして保存する"
#   ],
#   "引数": {"samples": "TeacherSample の列", "schema": "schema", "path": "保存先", "source": "出所（light・official など）"},
#   "戻り値": {"path": "保存したパス", "rows": "行数"},
#   "副作用": ["path に npz を書く"],
#   "エラー": {"FirewallViolation": "検査失敗", "ValueError": "行が無い"}
# }
def write_student_shard(samples: Sequence[TeacherSample], schema: Schema, path: Path, source: str) -> tuple:
    if not samples:
        raise ValueError("保存するサンプルがありません")
    xs, pis, vs, results, weights, uncs = [], [], [], [], [], []
    for sample in samples:
        sample.validate(schema)
        xs.append(DeployInput.from_mapping(schema, sample.deploy).vector)
        pis.append(sample.target.soft_policy.astype(np.float32))
        vs.append(np.float32(sample.target.value))
        weights.append(np.float32(distill_weight(sample.target)))
        uncs.append(np.float32(sample.target.value_std + sample.target.teacher_disagreement))
        result = sample.privileged.get("game_result", None)
        results.append(np.float32(np.nan) if result is None else np.float32(result))
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    np.savez_compressed(
        path,
        x=np.stack(xs).astype(np.float32),
        pi=np.stack(pis),
        v=np.asarray(vs, dtype=np.float32),
        result=np.asarray(results, dtype=np.float32),
        weight=np.asarray(weights, dtype=np.float32),
        unc=np.asarray(uncs, dtype=np.float32),
        source=np.asarray(source),
    )
    return path, len(samples)


# {
#   "責務": {"read_student_shard": "write_student_shard で書いた shard を読む"},
#   "処理": ["npz の全配列を辞書にする"],
#   "引数": {"path": "shard のパス"},
#   "戻り値": {"arrays": "配列名から配列への辞書"}
# }
def read_student_shard(path: Path) -> Dict[str, np.ndarray]:
    with np.load(Path(path), allow_pickle=False) as data:
        return {k: data[k] for k in data.files}


# {
#   "責務": {"dump_jsonl": "TeacherSample の列を JSON Lines に保存する（特権を含む内部保存）"},
#   "処理": ["1 行 1 サンプルで書く"],
#   "引数": {"samples": "TeacherSample の列", "path": "保存先"},
#   "戻り値": {"count": "件数"},
#   "副作用": ["path に書く"]
# }
def dump_jsonl(samples: Sequence[TeacherSample], path: Path) -> int:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8") as fh:
        for sample in samples:
            fh.write(json.dumps(sample.to_record(), ensure_ascii=False, sort_keys=True) + "\n")
    return len(samples)


# {
#   "責務": {"load_jsonl": "dump_jsonl の出力を読み戻す"},
#   "処理": ["1 行ずつ TeacherSample に戻す"],
#   "引数": {"path": "保存元"},
#   "戻り値": {"samples": "TeacherSample のリスト"}
# }
def load_jsonl(path: Path) -> List[TeacherSample]:
    with Path(path).open(encoding="utf-8") as fh:
        return [TeacherSample.from_record(json.loads(line)) for line in fh if line.strip()]


__all__ = [
    "REQUIRED_METADATA",
    "TeacherSample",
    "make_metadata",
    "export_deploy_dataset",
    "write_student_shard",
    "read_student_shard",
    "dump_jsonl",
    "load_jsonl",
]
