"""visibility-aware dataset と再解析（provenance）の検査（Issue #316）。"""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import numpy as np

from support import make_sample  # noqa: E402
from privileged_distill.dataset import TeacherSample, dump_jsonl, export_deploy_dataset, load_jsonl, make_metadata, read_student_shard, write_student_shard  # noqa: E402
from privileged_distill.firewall import FirewallViolation  # noqa: E402
from privileged_distill.reanalysis import reanalyze  # noqa: E402
from privileged_distill.teacher import TeacherCommittee  # noqa: E402
from support import FixedExpert  # noqa: E402
from yuna.config import yuna_schema  # noqa: E402


class DatasetTest(unittest.TestCase):
    # {
    #   "責務": {"test_validate_rejects_mixed_regions": "領域と可視性が対応しないサンプルを拒否することを確かめる"},
    #   "処理": ["特権項目を deploy 領域に入れたサンプルと、metadata が欠けたサンプルを検査する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_validate_rejects_mixed_regions(self):
        schema = yuna_schema()
        rng = np.random.default_rng(0)
        s = make_sample(rng)
        s.deploy["expert_outputs"] = np.zeros(3)
        with self.assertRaises(FirewallViolation):
            s.validate(schema)
        s = make_sample(rng)
        del s.metadata["provenance"]
        with self.assertRaises(FirewallViolation):
            s.validate(schema)

    # {
    #   "責務": {"test_export_contains_no_privileged": "生徒用 export が特権・metadata を含まないことを確かめる"},
    #   "処理": ["export の各行のキーを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_export_contains_no_privileged(self):
        rng = np.random.default_rng(1)
        rows = export_deploy_dataset([make_sample(rng) for _ in range(3)], yuna_schema())
        for row in rows:
            self.assertEqual(set(row), {"deploy", "target"})
            self.assertNotIn("expert_outputs", row["deploy"])
            self.assertNotIn("metadata", row)

    # {
    #   "責務": {"test_shard_has_no_privileged_columns": "学習 shard に特権列・metadata 列が無いことを確かめる"},
    #   "処理": ["shard を書いて読み、列名を確かめる。result 列だけが自己対局結果を運ぶ"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_shard_has_no_privileged_columns(self):
        rng = np.random.default_rng(2)
        samples = [make_sample(rng) for _ in range(4)]
        with tempfile.TemporaryDirectory() as tmp:
            path, rows = write_student_shard(samples, yuna_schema(), Path(tmp) / "s.npz", source="yuna_league")
            arrays = read_student_shard(path)
        self.assertEqual(rows, 4)
        self.assertEqual(set(arrays), {"x", "pi", "v", "result", "weight", "unc", "source"})
        self.assertEqual(arrays["x"].shape[0], 4)
        self.assertEqual(arrays["x"].shape[1], 8 + 5 + 3 + 1)

    # {
    #   "責務": {"test_jsonl_round_trip": "内部保存（特権を含む）の往復が同じ内容になることを確かめる"},
    #   "処理": ["JSON Lines に保存して読み戻す"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_jsonl_round_trip(self):
        rng = np.random.default_rng(3)
        s = make_sample(rng)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "a.jsonl"
            dump_jsonl([s], p)
            back = load_jsonl(p)[0]
        np.testing.assert_allclose(back.deploy["board_planes"], s.deploy["board_planes"])
        self.assertEqual(back.metadata["provenance"], s.metadata["provenance"])
        self.assertAlmostEqual(back.target.value, s.target.value)

    # {
    #   "責務": {"test_reanalysis_keeps_inputs_and_provenance": "再解析で入力を変えず、元の教師を保存することを確かめる"},
    #   "処理": ["新しい教師で作り直し、deploy・特権の値と original_teacher を比べる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_reanalysis_keeps_inputs_and_provenance(self):
        rng = np.random.default_rng(4)
        s = make_sample(rng, teacher_id="old-teacher")
        new_expert = FixedExpert("deep", [0.1, 0.1, 0.1, 0.1, 0.6], 0.9, cost=5.0)

        def relabel(sample):
            return TeacherCommittee([new_expert], units=10.0).evaluate(sample.privileged)

        (out,) = reanalyze([s], yuna_schema(), relabel, "new-teacher", "v2", "2026-12-18T00:00:00Z")
        np.testing.assert_allclose(out.deploy["board_planes"], s.deploy["board_planes"])
        self.assertEqual(out.metadata["original_teacher"], "old-teacher")
        self.assertEqual(out.metadata["relabel_teacher"], "new-teacher")
        self.assertEqual(out.metadata["relabel_version"], "v2")
        self.assertEqual(out.target.best_move, 4)

    # {
    #   "責務": {"test_metadata_builder": "make_metadata が必須項目を全て持つことを確かめる"},
    #   "処理": ["作った metadata の鍵を確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_metadata_builder(self):
        from privileged_distill.dataset import REQUIRED_METADATA

        meta = make_metadata("v", "t", 1.0, "yuna_league:L")
        self.assertTrue(all(k in meta for k in REQUIRED_METADATA))


if __name__ == "__main__":
    unittest.main()
