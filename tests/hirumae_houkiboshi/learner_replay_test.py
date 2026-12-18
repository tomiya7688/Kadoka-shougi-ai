"""game_replay.py と learner.py と train_value.py の純粋ロジックを検査する unittest。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

# tools/hirumae_houkiboshi を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hirumae_houkiboshi"))

import calibration as cal  # noqa: E402
import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402
import train_value as tv  # noqa: E402


# {
#   "責務": {"_record": "テスト用の局の記録を作る"},
#   "処理": ["指定の手順と結果を持つ辞書を返す"],
#   "引数": {"moves": "指し手の列", "result": "結果の文字列", "a_is_black": "engine a が先手か", "opening": "開始局面の手"},
#   "戻り値": {"record": "usi_match 形式の 1 局分の辞書"}
# }
def _record(moves: list[str], result: str, a_is_black: bool = True, opening: int = 0, game: int = 1) -> dict:
    return {
        "game": game,
        "opening": 0,
        "a_is_black": a_is_black,
        "result": result,
        "reason": "test",
        "plies": len(moves),
        "opening_moves": moves[:opening],
        "moves": moves,
        "move_times": [],
    }


class BoardTest(unittest.TestCase):
    def test_startpos_has_40_pieces_and_kings(self) -> None:
        board = gr.Board.from_sfen_board(gr.STARTPOS_BOARD)
        self.assertEqual(len(board.squares), 40)
        self.assertEqual(board.squares[(5, 9)], (gr.BLACK, "K", False))
        self.assertEqual(board.squares[(5, 1)], (gr.WHITE, "K", False))

    def test_plain_move_keeps_piece_and_square(self) -> None:
        board = gr.Board.from_sfen_board("9/9/9/9/4p4/9/9/9/4K4")
        board.squares[(4, 5)] = (gr.WHITE, "P", True)
        captured = board.apply_move("5i4h", gr.BLACK)
        self.assertIsNone(captured)
        self.assertEqual(board.squares[(4, 8)], (gr.BLACK, "K", False))

    def test_capture_of_promoted_piece_returns_base_type(self) -> None:
        board = gr.Board.from_sfen_board("9/9/9/9/9/9/9/9/4K4")
        board.squares[(4, 6)] = (gr.WHITE, "P", True)
        board.squares[(4, 9)] = (gr.BLACK, "K", False)
        board.squares[(4, 7)] = (gr.BLACK, "R", False)
        captured = board.apply_move("4g4f", gr.BLACK)
        self.assertEqual(captured, "P")
        self.assertEqual(board.hands[gr.BLACK]["P"], 1)

    def test_promotion_flag_is_set(self) -> None:
        board = gr.Board.from_sfen_board("9/9/9/9/9/9/9/9/4K4")
        board.squares[(2, 4)] = (gr.BLACK, "B", False)
        board.apply_move("2d8h+", gr.BLACK)
        self.assertEqual(board.squares[(8, 8)], (gr.BLACK, "B", True))

    def test_drop_uses_hand(self) -> None:
        board = gr.Board.from_sfen_board("9/9/9/9/9/9/9/9/4K4")
        board.hands[gr.BLACK]["P"] = 1
        board.apply_move("P*5g", gr.BLACK)
        self.assertEqual(board.squares[(5, 7)], (gr.BLACK, "P", False))
        self.assertEqual(board.hands[gr.BLACK]["P"], 0)

    def test_invalid_moves_raise(self) -> None:
        board = gr.Board.from_sfen_board(gr.STARTPOS_BOARD)
        with self.assertRaises(gr.ReplayError):
            board.apply_move("5e5d", gr.BLACK)
        with self.assertRaises(gr.ReplayError):
            board.apply_move("P*5e", gr.BLACK)
        with self.assertRaises(gr.ReplayError):
            board.apply_move("7g7f", gr.WHITE)


class ReplayTest(unittest.TestCase):
    def test_targets_are_from_side_to_move_view(self) -> None:
        # engine a が先手で勝つ。先手番の局面は +1、後手番の局面は -1。
        game = gr.replay_game(_record(["7g7f", "3c3d", "2g2f"], "a_win"))
        self.assertEqual(game["targets"].tolist(), [1.0, -1.0, 1.0, -1.0])
        self.assertEqual(game["features"].shape, (4, gr.FEATURE_DIM))

    def test_side_swap_flips_targets(self) -> None:
        game = gr.replay_game(_record(["7g7f", "3c3d"], "a_win", a_is_black=False))
        self.assertEqual(game["targets"].tolist(), [-1.0, 1.0, -1.0])

    def test_draw_gives_zero(self) -> None:
        game = gr.replay_game(_record(["7g7f", "3c3d"], "draw"))
        self.assertTrue(np.all(game["targets"] == 0.0))

    def test_opening_positions_are_excluded(self) -> None:
        # b_win（engine b は後手）。開始局面 2 手の後の局面（先手番 -1、後手番 +1）だけを数える。
        game = gr.replay_game(_record(["7g7f", "3c3d", "2g2f"], "b_win", opening=2))
        self.assertEqual(game["targets"].tolist(), [-1.0, 1.0])

    def test_unknown_result_raises(self) -> None:
        with self.assertRaises(gr.ReplayError):
            gr.replay_game(_record(["7g7f"], "unknown"))

    def test_prefix_mismatch_raises(self) -> None:
        record = _record(["7g7f", "3c3d"], "draw")
        record["opening_moves"] = ["2g2f"]
        with self.assertRaises(gr.ReplayError):
            gr.replay_game(record)

    def test_build_dataset_splits_by_game(self) -> None:
        records = [_record(["7g7f", "3c3d", "2g2f"], "a_win", game=i) for i in range(20)]
        splits = gr.build_dataset(records, seed=1)
        counts = {name: set(ids.tolist()) for name, (_, _, ids) in splits.items()}
        self.assertEqual(sum(len(v) for v in counts.values()), 20)
        self.assertFalse(counts["train"] & counts["test"])
        self.assertFalse(counts["train"] & counts["valid"])
        again = gr.build_dataset(records, seed=1)
        self.assertEqual(sorted(again["test"][2].tolist()), sorted(splits["test"][2].tolist()))


class LearnerTest(unittest.TestCase):
    def _synthetic(self, n: int = 400, seed: int = 3) -> tuple[np.ndarray, np.ndarray]:
        rng = np.random.default_rng(seed)
        x = rng.normal(size=(n, 4))
        y = np.clip(np.tanh(x[:, 0] - 0.5 * x[:, 1]), -1.0, 1.0)
        return x, y

    def test_two_hot_rows_sum_to_one_and_keep_mean(self) -> None:
        y = np.array([-1.0, -0.3, 0.0, 0.62, 1.0])
        target = ln._two_hot(y)
        self.assertTrue(np.allclose(target.sum(axis=1), 1.0))
        self.assertTrue(np.allclose(target @ ln.SUPPORT, y))

    def test_fit_reduces_loss_and_outputs_are_valid(self) -> None:
        x, y = self._synthetic()
        model = ln.DistValueModel(4, seed=5)
        history = model.fit(x, y, epochs=300, learning_rate=0.05)
        self.assertLess(history[-1], history[0])
        probs = model.predict_probs(x)
        self.assertTrue(np.allclose(probs.sum(axis=1), 1.0))
        quant = model.predict_quantiles(x)
        self.assertTrue(np.all(np.diff(quant, axis=1) >= 0.0))
        win = ln.DistValueModel.win_probability(probs)
        self.assertTrue(np.all((win >= 0.0) & (win <= 1.0)))

    def test_same_seed_gives_same_weights(self) -> None:
        x, y = self._synthetic(seed=9)
        a = ln.DistValueModel(4, seed=7)
        b = ln.DistValueModel(4, seed=7)
        a.fit(x, y, epochs=50)
        b.fit(x, y, epochs=50)
        self.assertTrue(np.array_equal(a.w_cat, b.w_cat))
        self.assertTrue(np.array_equal(a.w_q, b.w_q))

    def test_invalid_inputs_raise(self) -> None:
        model = ln.DistValueModel(4)
        with self.assertRaises(ln.LearnerError):
            model.fit(np.zeros((3, 3)), np.zeros(3))
        with self.assertRaises(ln.LearnerError):
            model.fit(np.zeros((3, 4)), np.array([0.0, 2.0, 0.0]))

    def test_checkpoint_roundtrip(self) -> None:
        x, y = self._synthetic(n=60)
        model = ln.DistValueModel(4, seed=2)
        model.fit(x, y, epochs=20)
        model.data_sha256 = "abcdef0123456789"
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ck.json"
            record = ln.save_checkpoint(model, path)
            loaded, _ = ln.load_checkpoint(path)
        self.assertTrue(record["model_version"].startswith(ln.MODEL_VERSION_PREFIX))
        self.assertTrue(np.allclose(loaded.predict_probs(x), model.predict_probs(x)))

    def test_mean_pinball_is_zero_for_perfect_quantiles(self) -> None:
        actual = np.array([0.2, -0.4])
        levels = (0.1, 0.5, 0.9)
        pred = np.repeat(actual[:, None], len(ln.QUANTILE_LEVELS), axis=1)
        self.assertAlmostEqual(tv.mean_pinball(ln.QUANTILE_LEVELS, pred, actual, levels), 0.0)


class RiskBucketTest(unittest.TestCase):
    def test_observed_win_counts_draw_as_half(self) -> None:
        win = np.array([0.9, 0.9])
        probs = np.array([[0.0] * 8 + [1.0], [0.0] * 8 + [1.0]])
        targets = np.array([0.0, 1.0])
        buckets = tv.risk_buckets(win, probs, targets)
        self.assertAlmostEqual(buckets["優勢"]["observed_win"], 0.75)

    def test_empty_bucket_has_zero_count(self) -> None:
        buckets = tv.risk_buckets(np.array([0.5]), np.full((1, 9), 1 / 9), np.array([0.0]))
        self.assertEqual(buckets["劣勢"], {"count": 0})


class CalibrationTest(unittest.TestCase):
    def test_platt_improves_overconfident_predictions(self) -> None:
        rng = np.random.default_rng(4)
        true_p = rng.uniform(0.2, 0.8, size=600)
        outcomes = (rng.uniform(size=600) < true_p).astype(float)
        overconfident = np.clip(true_p ** 3 / (true_p ** 3 + (1 - true_p) ** 3), 1e-3, 1 - 1e-3)
        before = cal.log_loss(overconfident.tolist(), outcomes.tolist())
        fit = tv.fit_platt(overconfident, outcomes)
        after = cal.log_loss(tv.apply_platt(overconfident, fit).tolist(), outcomes.tolist())
        self.assertLess(after, before)

    def test_categorical_quantiles_are_monotone(self) -> None:
        probs = np.array([[0.1, 0.1, 0.1, 0.1, 0.2, 0.1, 0.1, 0.1, 0.1]])
        q = tv.categorical_quantiles(probs, (0.1, 0.5, 0.9))
        self.assertTrue(np.all(np.diff(q[0]) >= 0.0))


if __name__ == "__main__":
    unittest.main()
