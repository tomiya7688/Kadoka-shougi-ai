"""ライムちゃんの学習（learner.py）の検査（Issue #310）。PyTorch と、lime_core_cli（環境変数 LIME_CORE_CLI）を使う。"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "lime_chan"))

import torch  # noqa: E402

import learn  # noqa: E402
import learner  # noqa: E402
from core_adapter import FEATURE_TERMS, CoreAdapter  # noqa: E402
from curriculum import MIX_KEYS  # noqa: E402

START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
CORE_BINARY: str | None = None
BUILD_DIR: str | None = None


# {
#   "責務": {"setUpModule": "lime_core_cli を用意する（環境変数があればそれを使い、無ければ一時ディレクトリでビルドする）"},
#   "副作用": ["一時ディレクトリを作る"]
# }
def setUpModule() -> None:
    global CORE_BINARY, BUILD_DIR
    CORE_BINARY = os.environ.get("LIME_CORE_CLI")
    if CORE_BINARY:
        return
    BUILD_DIR = tempfile.mkdtemp(prefix="lime-learn-build-")
    subprocess.run(["cmake", "-S", str(REPO_ROOT), "-B", BUILD_DIR, "-DCMAKE_BUILD_TYPE=Release"], check=True, capture_output=True)
    subprocess.run(["cmake", "--build", BUILD_DIR, "--target", "lime_core_cli", "-j2"], check=True, capture_output=True)
    CORE_BINARY = str(Path(BUILD_DIR) / "lime_core_cli")


# {
#   "責務": {"tearDownModule": "setUpModule で作った一時ディレクトリを消す"},
#   "副作用": ["一時ディレクトリを削除する"]
# }
def tearDownModule() -> None:
    if BUILD_DIR:
        shutil.rmtree(BUILD_DIR, ignore_errors=True)


# {
#   "責務": {"synthetic_example": "特徴量の 1 項目だけが手ごとに違う人工の例を作る（教師の手は、その項目が最小の手）"},
#   "引数": {"values": "手ごとの第 1 項目（material）の値"},
#   "戻り値": {"example": "Example"}
# }
def synthetic_example(values: list[int]) -> learner.Example:
    moves = tuple(f"m{index}" for index in range(len(values)))
    features = tuple((value, 0, 0, 0, 0, 0) for value in values)
    # 指した後は相手側の視点なので、相手の評価が最小の手が指す側にとって最良になる。
    label_index = values.index(min(values))
    return learner.Example("s", moves[label_index], moves, features, label_index)


class FeatureCommandTest(unittest.TestCase):
    def test_features_has_one_row_per_legal_move(self) -> None:
        with CoreAdapter(CORE_BINARY) as core:
            table = core.features(START)
            self.assertEqual(sorted(table), sorted(core.legal_moves(START)))
            self.assertTrue(all(len(values) == len(FEATURE_TERMS) for values in table.values()))

    def test_default_spec_score_matches_features(self) -> None:
        # 1 手読みの最善手は、material と king_safety の和（指した後の相手側の視点）が最小の手に一致する。
        with CoreAdapter(CORE_BINARY) as core:
            table = core.features(START)
            best = min(table, key=lambda move: (table[move][0] + table[move][1], move))
            probe = core.search(START, 1, 20000)
            self.assertEqual(table[probe.bestmove][0] + table[probe.bestmove][1], table[best][0] + table[best][1])

    def test_build_example_labels_with_deep_search(self) -> None:
        with CoreAdapter(CORE_BINARY) as core:
            example = learner.build_example(core, START, 3, 20000)
            self.assertIsNotNone(example)
            self.assertEqual(example.label, core.search(START, 3, 20000).bestmove)
            self.assertEqual(example.moves[example.label_index], example.label)


class SpecTest(unittest.TestCase):
    def test_default_weights_make_default_ratio(self) -> None:
        spec = learner.weights_to_spec(learner.DEFAULT_WEIGHTS)
        self.assertEqual(spec, "material=20,king_safety=20,mobility=0,piece_square=0,pawn_advance=0,hanging_piece=0")

    def test_wrong_length_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            learner.weights_to_spec((1.0, 2.0))

    def test_spec_is_accepted_by_core(self) -> None:
        with CoreAdapter(CORE_BINARY) as core:
            probe = core.search(START, 1, 1000, learner.weights_to_spec((1.0, 0.5, 0.2, 0.1, 0.0, -0.1)))
            self.assertIn(probe.bestmove, core.legal_moves(START))

    def test_split_is_stable_per_parent(self) -> None:
        self.assertEqual(learner.split_of_state(START), learner.split_of_state(START.rsplit(" ", 1)[0] + " 99"))


class TrainTest(unittest.TestCase):
    def test_training_reduces_loss_and_moves_toward_the_signal(self) -> None:
        device = learner.make_device("cpu", 1, 512, Path(tempfile.mkdtemp(prefix="lime-learn-work-")))
        self.assertEqual(device.name, "cpu")
        examples = [synthetic_example([100 + 10 * ((index + shift) % 5) for shift in range(5)]) for index in range(40)]
        pools = {"recent_failures": examples}
        mix = {name: (1.0 if name == "recent_failures" else 0.0) for name in MIX_KEYS}
        result = learner.train_weights(device, pools, mix, steps=60, batch=32, l2=0.0, seed=3)
        self.assertLess(result.losses[-1], result.losses[0])
        # 教師は material が最小の手。重みは正のままで、増える方向に動く。
        self.assertGreater(result.weights[0], learner.DEFAULT_WEIGHTS[0])
        self.assertEqual(result.pool_draws["recent_failures"], 60 * 32)

    def test_empty_pool_spills_to_general_replay(self) -> None:
        device = learner.make_device("cpu", 1, 512, Path(tempfile.mkdtemp(prefix="lime-learn-work-")))
        examples = [synthetic_example([5, 1, 9]) for _ in range(8)]
        mix = {"general_replay": 0.5, "recent_failures": 0.5, "historical_hard": 0.0, "generated_adversarial": 0.0, "random_audit": 0.0}
        result = learner.train_weights(device, {"general_replay": examples}, mix, steps=5, batch=10, seed=1)
        self.assertEqual(result.pool_draws["general_replay"], 50)
        self.assertEqual(result.pool_draws["recent_failures"], 0)

    def test_no_examples_is_an_error(self) -> None:
        device = learner.make_device("cpu", 1, 512, Path(tempfile.mkdtemp(prefix="lime-learn-work-")))
        with self.assertRaises(ValueError):
            learner.train_weights(device, {}, {name: 1.0 for name in MIX_KEYS}, steps=1)

    def test_training_is_reproducible(self) -> None:
        device = learner.make_device("cpu", 1, 512, Path(tempfile.mkdtemp(prefix="lime-learn-work-")))
        examples = [synthetic_example([3, 1, 4, 1 + index % 3]) for index in range(10)]
        mix = {name: 1.0 for name in MIX_KEYS}
        pools = {"general_replay": examples, "recent_failures": examples}
        first = learner.train_weights(device, pools, mix, steps=20, batch=16, seed=5)
        second = learner.train_weights(device, pools, mix, steps=20, batch=16, seed=5)
        self.assertEqual(first.weights, second.weights)

    def test_gpu_request_falls_back_to_cpu_when_unavailable(self) -> None:
        device = learner.make_device("gpu", 1, 512, Path(tempfile.mkdtemp(prefix="lime-learn-work-")))
        if torch.cuda.is_available():
            self.assertEqual(device.name, "gpu")
        else:
            self.assertEqual(device.name, "cpu")
            self.assertTrue(device.fallback_reason)


class AccuracyTest(unittest.TestCase):
    def test_accuracy_and_recurrence(self) -> None:
        with CoreAdapter(CORE_BINARY) as core:
            example = learner.build_example(core, START, 3, 20000)
            self.assertEqual(learner.accuracy(core, [example], learner.weights_to_spec(learner.DEFAULT_WEIGHTS), 3, 20000), 1.0)
            self.assertIsNone(learner.accuracy(core, [], "material=1", 1, 1000))
            self.assertEqual(learner.recurrence(core, [(example, example.label)], learner.weights_to_spec(learner.DEFAULT_WEIGHTS), 3, 20000), 1.0)
            self.assertIsNone(learner.recurrence(core, [], "material=1", 1, 1000))


class VariantTest(unittest.TestCase):
    def test_label_variants_are_new_positions_with_labels(self) -> None:
        with CoreAdapter(CORE_BINARY) as core:
            variants = learn.label_variants(core, START, 3, 1, 20000)
            self.assertGreaterEqual(len(variants), 3)
            self.assertNotIn(START, [item.sfen for item in variants])
            for item in variants:
                self.assertIn(item.label, item.moves)


if __name__ == "__main__":
    unittest.main()
