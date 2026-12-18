"""schema.py・versioning.py・manifest.py の検査（失敗記録、状態遷移、版管理、公式 AI manifest）。"""

from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import manifest  # noqa: E402
import schema  # noqa: E402
import versioning  # noqa: E402


# 検査を通る失敗記録の見本を作る。
def sample_record(**overrides) -> schema.FailureRecord:
    base = dict(
        failure_id="f-1",
        game="shogi",
        ply=12,
        state="sfen-a",
        actual_move="7g7f",
        result="loss",
        severity=0.5,
        confidence_at_failure=0.9,
        root_cause_tags=("horizon_search",),
        source="self_play",
        source_model="model-hash-1",
        split="training",
        status="unresolved",
    )
    base.update(overrides)
    return schema.FailureRecord(**base)


class FailureRecordTest(unittest.TestCase):
    """失敗記録の検査と辞書との相互変換を試す。"""

    # 正しい記録は検査を通る。
    def test_valid_record_passes(self) -> None:
        record = schema.validate_record(sample_record())
        self.assertEqual(record.failure_id, "f-1")

    # 未知の分類は、ゲーム固有の分類を渡さない限り拒否する。
    def test_unknown_tag_rejected_until_extra_tags_given(self) -> None:
        record = sample_record(root_cause_tags=("shogi_only_tag",))
        with self.assertRaises(schema.FailureRecordError):
            schema.validate_record(record)
        self.assertEqual(schema.validate_record(record, {"shogi": ["shogi_only_tag"]}), record)

    # 分類が空の記録は拒否する（分類できない場合も候補を置く）。
    def test_empty_tags_rejected(self) -> None:
        with self.assertRaises(schema.FailureRecordError):
            schema.validate_record(sample_record(root_cause_tags=()))

    # 範囲外の深刻度と、負の手数は拒否する。
    def test_range_errors_rejected(self) -> None:
        with self.assertRaises(schema.FailureRecordError):
            schema.validate_record(sample_record(severity=1.5))
        with self.assertRaises(schema.FailureRecordError):
            schema.validate_record(sample_record(ply=-1))

    # 検出した手数が、記録の手数より後ろなら拒否する。
    def test_detection_after_ply_rejected(self) -> None:
        with self.assertRaises(schema.FailureRecordError):
            schema.validate_record(sample_record(ply=3, earliest_detectable_mistake=5))

    # 辞書へ変換し、戻すと同じ記録になる。
    def test_round_trip_dict(self) -> None:
        record = sample_record(stronger_alternatives=("2g2f",), reproduction={"seed": 3})
        data = schema.to_dict(record)
        self.assertEqual(data["root_cause_tags"], ["horizon_search"])
        self.assertEqual(schema.from_dict(json.loads(json.dumps(data))), record)

    # 必須項目が欠けた辞書は拒否し、欠けた項目名を示す。
    def test_missing_required_field_reported(self) -> None:
        data = schema.to_dict(sample_record())
        del data["state"]
        with self.assertRaises(schema.FailureRecordError) as context:
            schema.from_dict(data)
        self.assertIn("state", str(context.exception))

    # 状態の遷移は、新規・合格・再発で決まる。
    def test_status_transitions(self) -> None:
        self.assertEqual(schema.transition_status(None, "new"), "unresolved")
        self.assertEqual(schema.transition_status("unresolved", "pass"), "resolved")
        self.assertEqual(schema.transition_status("resolved", "fail"), "reopened")
        self.assertEqual(schema.transition_status("reopened", "pass"), "resolved")
        self.assertEqual(schema.transition_status("unresolved", "fail"), "unresolved")
        with self.assertRaises(schema.FailureRecordError):
            schema.transition_status("bogus", "pass")


class CheckpointVersionTest(unittest.TestCase):
    """版管理の設定の識別子、系譜、ablation を試す。"""

    # 同じ設定なら、キーの順が違っても同じ識別子になる。
    def test_config_hash_is_order_independent(self) -> None:
        self.assertEqual(versioning.config_hash({"a": 1, "b": 2}), versioning.config_hash({"b": 2, "a": 1}))
        self.assertNotEqual(versioning.config_hash({"a": 1}), versioning.config_hash({"a": 2}))

    # 版は親をたどって初版から並ぶ。ablation は要素ごとに残る。
    def test_lineage_and_ablation(self) -> None:
        ledger = versioning.CheckpointLedger()
        first = ledger.append({"lr": 0.1}, ["初版"])
        second = ledger.append({"lr": 0.05}, ["学習率を下げた"], parent_version=first.version)
        ledger.record_ablation(second.version, "replay_mix", -0.02)
        chain = ledger.lineage(second.version)
        self.assertEqual([item.version for item in chain], [1, 2])
        self.assertEqual(chain[1].ablation, {"replay_mix": -0.02})

    # 親が無い版、変更内容が空の版、有限でない差は拒否する。
    def test_ledger_rejects_bad_input(self) -> None:
        ledger = versioning.CheckpointLedger()
        with self.assertRaises(versioning.CheckpointVersionError):
            ledger.append({}, ["x"], parent_version=9)
        first = ledger.append({}, ["初版"])
        with self.assertRaises(versioning.CheckpointVersionError):
            ledger.append({}, [])
        with self.assertRaises(versioning.CheckpointVersionError):
            ledger.record_ablation(first.version, "x", float("nan"))


class ManifestTest(unittest.TestCase):
    """公式 AI manifest の契約と、汎用 Preset との分離を試す。"""

    # 組み立てた manifest は契約を満たす。
    def test_built_manifest_is_valid(self) -> None:
        self.assertEqual(manifest.validate_manifest(manifest.build_manifest())["id"], "lime_chan")

    # 公式 AI の manifest ファイルは、組み立て関数の出力と一致する。
    def test_manifest_file_matches_builder(self) -> None:
        path = REPO_ROOT / "official" / "lime_chan" / "manifest.json"
        with open(path, encoding="utf-8") as f:
            self.assertEqual(json.load(f), manifest.build_manifest())

    # 汎用 Preset として登録した manifest は拒否する（#302 との分離）。
    def test_preset_registration_rejected(self) -> None:
        data = manifest.build_manifest()
        data["registered_as_preset"] = True
        with self.assertRaises(ValueError):
            manifest.validate_manifest(data)

    # Preset の参照に汎用の接頭辞以外があれば拒否する。
    def test_foreign_preset_ref_rejected(self) -> None:
        data = manifest.build_manifest()
        data["generic_preset_refs"] = ["lime_chan.internal"]
        with self.assertRaises(ValueError):
            manifest.validate_manifest(data)

    # 昇格の 5 集合が揃っていない manifest は拒否する。
    def test_missing_gate_set_rejected(self) -> None:
        data = manifest.build_manifest()
        data["gate_sets"] = data["gate_sets"][:-1]
        with self.assertRaises(ValueError):
            manifest.validate_manifest(data)

    # 既定値はすべて仮の値として Issue 番号を持つ（manifest の provisional_issue、#310）。
    def test_defaults_are_provisional_with_issue(self) -> None:
        self.assertEqual(manifest.build_manifest()["provisional_issue"], 310)  # 仮の値の Issue: #310
        self.assertTrue(set(manifest.DEFAULT_SETTINGS) >= {"ab_min_games", "heldout_min_gain"})


if __name__ == "__main__":
    unittest.main()
