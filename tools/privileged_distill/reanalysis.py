"""post-game reanalysis: 古いサンプルの target だけを新しい教師で作り直す（provenance を保存する）（Issue #316）。

deploy 入力と特権入力は変えず、target と再解析の metadata（元の教師・再解析の教師・版・時刻）だけを更新します。
"""

from __future__ import annotations

from typing import Callable, Iterable, List

from .dataset import TeacherSample
from .firewall import Schema
from .teacher import RichTarget


# {
#   "責務": {"reanalyze": "サンプルの target を新しい教師で作り直し、provenance を残す"},
#   "処理": [
#     "各サンプルについて、元の deploy・特権入力を変えずに新しい教師 target を作る",
#     "original_teacher は元の値を保持し、relabel_* を新しい値にする",
#     "作り直した後も schema と metadata の検査を通す"
#   ],
#   "引数": {
#     "samples": "TeacherSample の列",
#     "schema": "schema",
#     "relabel_fn": "TeacherSample を受けて新しい RichTarget を返す関数",
#     "relabel_teacher": "新しい教師の ID",
#     "relabel_version": "再解析の版",
#     "relabel_timestamp": "再解析の時刻（文字列）"
#   },
#   "戻り値": {"samples": "再解析後の TeacherSample の列"},
#   "エラー": {"FirewallViolation": "検査に失敗（schema と合わない）"}
# }
def reanalyze(
    samples: Iterable[TeacherSample],
    schema: Schema,
    relabel_fn: Callable[[TeacherSample], RichTarget],
    relabel_teacher: str,
    relabel_version: str,
    relabel_timestamp: str,
) -> List[TeacherSample]:
    out: List[TeacherSample] = []
    for sample in samples:
        sample.validate(schema)
        new_target = relabel_fn(sample)
        metadata = dict(sample.metadata)
        metadata["relabel_teacher"] = relabel_teacher
        metadata["relabel_version"] = relabel_version
        metadata["relabel_timestamp"] = relabel_timestamp
        metadata["teacher_compute"] = float(new_target.compute_units)
        new_sample = TeacherSample(deploy=dict(sample.deploy), privileged=dict(sample.privileged), target=new_target, metadata=metadata)
        new_sample.validate(schema)
        out.append(new_sample)
    return out


__all__ = ["reanalyze"]
