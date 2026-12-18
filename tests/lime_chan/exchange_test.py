"""exchange.py の検査（成果物の共有 I/F、消費側の選択、賢者メリースライムの Expert I/F）と、1 周期の通し。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import exchange  # noqa: E402
import schema  # noqa: E402


def artifact(artifact_id: str, kind: str = "hard_position_pack", difficulty: int = 1, tags=("horizon_search",)):
    """検査を通る成果物の見本を作る。"""
    return exchange.TrainingCenterArtifact(
        artifact_id=artifact_id,
        kind=kind,
        source_ai="lime_chan",
        source_version=1,
        difficulty=difficulty,
        root_cause_tags=tuple(tags),
        payload={"states": ["sfen-a"]},
        provenance={"generator": "test"},
    )


class ArtifactTest(unittest.TestCase):
    """成果物の検査、JSON Lines の読み書き、消費側の選択を試す。"""

    # 未知の種類と、JSON にできない中身は拒否する。
    def test_invalid_artifact_rejected(self) -> None:
        with self.assertRaises(exchange.ExchangeError):
            exchange.validate_artifact(artifact("a1", kind="unknown"))
        bad = artifact("a2")
        object.__setattr__(bad, "payload", {"x": object()})
        with self.assertRaises(exchange.ExchangeError):
            exchange.validate_artifact(bad)

    # 書いてから読むと、同じ成果物になる。
    def test_json_lines_round_trip(self) -> None:
        items = [artifact("a1"), artifact("a2", kind="regression_test", difficulty=3)]
        text = exchange.dump_artifacts(items)
        self.assertEqual(exchange.load_artifacts(text), items)

    # 壊れた行は、行番号つきで拒否する。
    def test_broken_line_reports_line_number(self) -> None:
        text = exchange.dump_artifacts([artifact("a1")]) + "{not json}\n"
        with self.assertRaises(exchange.ExchangeError) as context:
            exchange.load_artifacts(text)
        self.assertIn("2 行目", str(context.exception))

    # 消費側は、重みが 0 の種類、難易度の範囲外、分類の合わない成果物を使わない。
    def test_consumer_selection_is_optional(self) -> None:
        items = [
            artifact("a1", kind="hard_position_pack", difficulty=2),
            artifact("a2", kind="failure_cluster", difficulty=2),
            artifact("a3", kind="hard_position_pack", difficulty=9),
            artifact("a4", kind="hard_position_pack", difficulty=2, tags=("endgame_weakness",)),
        ]
        profile = exchange.ConsumerProfile(
            ai_id="kataihyo",
            weights={"hard_position_pack": 0.5},
            min_difficulty=0,
            max_difficulty=5,
            accepted_tags=frozenset({"horizon_search"}),
        )
        selected = exchange.select_artifacts(items, profile)
        self.assertEqual([(item.artifact_id, weight) for item, weight in selected], [("a1", 0.5)])

    # 重みが範囲外なら拒否する。
    def test_bad_weight_rejected(self) -> None:
        with self.assertRaises(exchange.ExchangeError):
            exchange.select_artifacts([artifact("a1")], exchange.ConsumerProfile("x", {"hard_position_pack": 2.0}))


class SageInterfaceTest(unittest.TestCase):
    """賢者メリースライムの Expert 連携（問い合わせ、応答、失敗の取り込み）を試す。"""

    # 失敗の記録の見本を作る。
    def record(self, failure_id: str, state: str, counterexample=None) -> schema.FailureRecord:
        return schema.FailureRecord(
            failure_id=failure_id,
            game="shogi",
            ply=5,
            state=state,
            actual_move="7g7f",
            result="loss",
            severity=0.4,
            confidence_at_failure=0.8,
            root_cause_tags=("tactical_oversight",),
            source="sage",
            source_model="sage-v1",
            split="heldout",
            status="resolved",
            counterexample=counterexample,
        )

    # 同じ局面の失敗から、弱点・反例・確信度・回帰の警告を返す。
    def test_answer_contains_all_fields(self) -> None:
        failures = [self.record("f-1", "sfen-a", counterexample="2g2f"), self.record("f-2", "sfen-b")]
        request = exchange.SageExpertRequest(position_key="sfen-a", candidate_moves=("2g2f",))
        response = exchange.answer_sage_request(request, failures, regression_ids={"f-1"})
        self.assertEqual(response.failure_similarity, 1.0)
        self.assertEqual(response.known_weakness_signatures, ("tactical_oversight",))
        self.assertEqual(response.adversarial_candidates, ("2g2f",))
        self.assertEqual(response.hard_position_confidence, 0.8)
        self.assertEqual(response.regression_warnings, ("regression:f-1",))

    # 該当する失敗が無ければ、類似度 0 と空の応答を返す。
    def test_no_match_gives_empty_response(self) -> None:
        request = exchange.SageExpertRequest(position_key="none", candidate_moves=())
        response = exchange.answer_sage_request(request, [self.record("f-1", "sfen-a")], set())
        self.assertEqual(response.failure_similarity, 0.0)
        self.assertEqual(response.known_weakness_signatures, ())
        self.assertEqual(response.hard_position_confidence, 0.0)

    # 賢者メリースライム由来でない記録は取り込まない。取り込めた記録は由来が sage。
    def test_failure_from_sage_requires_sage_source(self) -> None:
        data = schema.to_dict(self.record("f-9", "sfen-z"))
        self.assertEqual(exchange.failure_from_sage(data).source, "sage")
        data["source"] = "self_play"
        with self.assertRaises(exchange.ExchangeError):
            exchange.failure_from_sage(data)


if __name__ == "__main__":
    unittest.main()
