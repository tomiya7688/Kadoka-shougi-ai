"""tests/yuna の共通補助: 観測値・教師サンプル・固定の専門家を作る（Issue #316）。"""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))

from privileged_distill.dataset import TeacherSample, make_metadata  # noqa: E402
from privileged_distill.teacher import ExpertOutput, TeacherCommittee  # noqa: E402
from yuna.config import YUNA_SCHEMA_VERSION, yuna_schema  # noqa: E402

POLICY_DIM = 5


# {
#   "責務": {"FixedExpert": "決まった出力を返すテスト用の専門家"},
#   "処理": ["evaluate で保存した ExpertOutput を返す"],
#   "引数": {"name": "名前", "policy": "方策", "value": "価値", "cost": "計算量"},
#   "戻り値": {},
#   "フィールド": {"name": "名前"}
# }
class FixedExpert:
    def __init__(self, name, policy, value, cost=1.0, calibration=1.0, strength=1.0):
        self.name = name
        self._out = ExpertOutput(name, np.asarray(policy, dtype=np.float64), value, cost, strength, calibration)

    # {
    #   "責務": {"evaluate": "固定の出力を返す"},
    #   "処理": ["保存した出力を返す"],
    #   "引数": {"state": "無視する", "budget": "無視する"},
    #   "戻り値": {"output": "ExpertOutput"}
    # }
    def evaluate(self, state, budget):
        return self._out


# {
#   "責務": {"make_deploy": "生徒項目を全て持つ観測値を作る"},
#   "処理": ["乱数で各項目の値を作る"],
#   "引数": {"rng": "乱数生成器"},
#   "戻り値": {"deploy": "項目名から値への辞書"}
# }
def make_deploy(rng):
    return {
        "board_planes": rng.standard_normal((2, 2, 2)).astype(np.float32),
        "legal_mask": rng.integers(0, 2, size=POLICY_DIM).astype(np.float32),
        "move_history": rng.standard_normal(3).astype(np.float32),
        "time_budget": np.float32(rng.uniform(0.5, 1.0)),
    }


# {
#   "責務": {"make_target": "2 人の専門家の委員会から RichTarget を作る"},
#   "処理": ["ランダムな方策 2 つを委員会に入れて統合する"],
#   "引数": {"rng": "乱数生成器"},
#   "戻り値": {"target": "RichTarget"}
# }
def make_target(rng):
    def pol():
        p = rng.uniform(0.05, 1.0, size=POLICY_DIM)
        return p / p.sum()

    experts = [FixedExpert("e1", pol(), float(rng.uniform(-1, 1)), cost=2.0), FixedExpert("e2", pol(), float(rng.uniform(-1, 1)), cost=3.0)]
    return TeacherCommittee(experts, units=100.0, temperature=1.0).evaluate(None)


# {
#   "責務": {"make_sample": "教師サンプル（4 領域すべて）を作る"},
#   "処理": ["観測値・特権値・target・metadata を揃える"],
#   "引数": {"rng": "乱数生成器", "provenance": "出所", "teacher_id": "教師 ID"},
#   "戻り値": {"sample": "TeacherSample"}
# }
def make_sample(rng, provenance="yuna_league:L1", teacher_id="teacher-a"):
    schema = yuna_schema()
    deploy = make_deploy(rng)
    privileged = {
        "teacher_search_tree": rng.standard_normal(4),
        "expert_outputs": rng.standard_normal(3),
        "game_result": float(rng.choice([-1.0, 0.0, 1.0])),
    }
    meta = make_metadata(schema.version, teacher_id, 100.0, provenance)
    return TeacherSample(deploy=deploy, privileged=privileged, target=make_target(rng), metadata=meta)


__all__ = ["POLICY_DIM", "FixedExpert", "make_deploy", "make_target", "make_sample", "YUNA_SCHEMA_VERSION"]
