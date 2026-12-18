"""あなたはhejkrfikfですか？（#322）の学習型・League 登録・Expert I/F の検査（unittest）。"""

from __future__ import annotations

import shutil
import sys
import unittest
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "hejkrfik"))
sys.path.insert(0, str(REPO / "tools"))

import hejkrfik as hk  # noqa: E402
import league as lg  # noqa: E402
import learned as ln  # noqa: E402


# {
#   "責務": {"_constant_model": "どの候補にも同じ P(YES) を返す学習済み形式の判定器を作る"},
#   "処理": ["重みを 0 にし、出力のバイアスだけを logit にする"],
#   "引数": {"p": "P(YES) の値（0 より大きく 1 より小さい）"},
#   "戻り値": "LearnedAcceptModel",
#   "副作用": ["なし"]
# }
def _constant_model(p: float) -> ln.LearnedAcceptModel:
    width = ln.FEATURE_COUNT
    logit = float(np.log(p / (1 - p)))
    return ln.LearnedAcceptModel(
        w1=np.zeros((width, ln.HIDDEN_WIDTH), dtype=np.float32),
        b1=np.zeros(ln.HIDDEN_WIDTH, dtype=np.float32),
        w2=np.zeros(ln.HIDDEN_WIDTH, dtype=np.float32),
        b2=np.array([logit], dtype=np.float32),
    )


# {
#   "責務": {"LearnedTest": "学習型の判定器・ラベル・閾値・順序・継続価値を確かめる"},
#   "処理": ["特徴の形と拒否履歴、ラベルの作り方、学習の出力範囲、閾値の選び方、学習順序、継続価値を検査する"],
#   "補足": ["学習は少ない epoch と少数局面で行い、速さを保つ"]
# }
class LearnedTest(unittest.TestCase):
    # {
    #   "責務": {"test_features_include_rejection_history": "拒否履歴が特徴に入ることを確かめる"},
    #   "処理": ["履歴なしと履歴ありで特徴を作り、履歴の項目だけが変わることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_features_include_rejection_history(self) -> None:
        move = hk.Move(to_sq=10, from_sq=3)
        base = hk.QuestionContext(move, 1, 1, 2, 1, 3, 0.0)
        with_history = hk.QuestionContext(move, 1, 1, 2, 1, 3, 0.0, rejected_values=(0.9, 0.3))
        a = ln.question_features(base)
        b = ln.question_features(with_history)
        self.assertEqual(a.shape, (ln.FEATURE_COUNT,))
        self.assertEqual(np.nonzero(a != b)[0].tolist(), [5, 6])
        self.assertAlmostEqual(float(b[5]), 0.6, places=5)
        self.assertAlmostEqual(float(b[6]), 0.9)

    # {
    #   "責務": {"test_labels_by_mode": "ラベルの 3 種類が想定どおりに作られることを確かめる"},
    #   "処理": ["教師値が最大付近なら反事実は 1、対局結果は教師値の割合で配分される", "混合は重み付き和になる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_labels_by_mode(self) -> None:
        self.assertEqual(ln.make_label(0.80, 0.82, 0.0, ln.LABEL_COUNTERFACTUAL), 1.0)
        self.assertEqual(ln.make_label(0.50, 0.82, 0.0, ln.LABEL_COUNTERFACTUAL), 0.0)
        self.assertAlmostEqual(ln.make_label(0.5, 1.0, 1.0, ln.LABEL_GAME_RESULT), 0.5)
        mixed = ln.make_label(0.5, 1.0, 1.0, ln.LABEL_MIXED)
        self.assertAlmostEqual(mixed, ln.GAME_LABEL_WEIGHT * 0.0 + (1 - ln.GAME_LABEL_WEIGHT) * 0.5)
        with self.assertRaises(ValueError):
            ln.make_label(0.5, 1.0, 1.0, "unknown")

    # {
    #   "責務": {"test_training_outputs_probabilities": "学習後の P(YES) が 0 から 1 に入り、デバイスの記録が残ることを確かめる"},
    #   "処理": ["少数局面で学習し、候補の値を確かめる", "GPU が無ければ CPU と理由が記録されることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["torch を使う"]
    # }
    def test_training_outputs_probabilities(self) -> None:
        positions = ln.synthetic_positions(8, seed=3)
        model, net, device = ln.train_accept_model(positions, mode=ln.LABEL_MIXED, epochs=20, seed=0)
        for moves, _, _ in positions:
            for move in moves:
                ctx = hk.QuestionContext(move, 0, 1, 1, 0, len(moves) - 1, 0.0)
                self.assertTrue(0.0 <= model.accept_value(ctx) <= 1.0)
        self.assertIn(device["name"], ("cpu", "gpu"))
        if device["name"] == "cpu":
            self.assertTrue(device["fallback_reason"] or device["requested"] == "cpu")

    # {
    #   "責務": {"test_model_roundtrip": "判定器を dict にして戻しても同じ値になることを確かめる"},
    #   "処理": ["同じ質問に対する値を比べる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_model_roundtrip(self) -> None:
        model = _constant_model(0.3)
        restored = ln.LearnedAcceptModel.from_dict(model.to_dict())
        ctx = hk.QuestionContext(hk.Move(to_sq=1, from_sq=2), 0, 1, 1, 0, 0, 0.0)
        self.assertAlmostEqual(model.accept_value(ctx), restored.accept_value(ctx), places=6)
        self.assertAlmostEqual(model.accept_value(ctx), 0.3, places=5)

    # {
    #   "責務": {"test_threshold_is_from_grid": "閾値が事前登録した候補から選ばれることを確かめる"},
    #   "処理": ["定数判定器で閾値を選び、grid の中にあることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_threshold_is_from_grid(self) -> None:
        positions = ln.synthetic_positions(4, seed=5)
        best, table = ln.select_threshold(_constant_model(0.6), positions)
        self.assertIn(best, ln.THRESHOLD_GRID)
        self.assertEqual(set(table), set(ln.THRESHOLD_GRID))

    # {
    #   "責務": {"test_learned_order_follows_scores": "学習順序が点数の高い候補から先に問うことを確かめる"},
    #   "処理": ["点数関数で先頭候補を求め、order_moves の先頭と一致することを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_learned_order_follows_scores(self) -> None:
        moves = [hk.Move(to_sq=i, from_sq=0) for i in range(1, 6)]

        def scorer(move: hk.Move) -> float:
            return -abs(move.to_sq - 3)

        ordered = hk.order_moves(moves, hk.ORDER_LEARNED, scorer=scorer)
        self.assertEqual(ordered[0].to_sq, 3)
        with self.assertRaises(ValueError):
            hk.order_moves(moves, hk.ORDER_LEARNED)

    # {
    #   "責務": {"test_continue_value_is_mean_of_remaining": "継続価値が残り候補の P(YES) の平均になることを確かめる"},
    #   "処理": ["定数判定器で残りが全て 0.4 なら継続価値も 0.4、残りが無いなら 0.0 を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_continue_value_is_mean_of_remaining(self) -> None:
        model = _constant_model(0.4)
        cont = ln.learned_continue_value(model)
        move = hk.Move(to_sq=1, from_sq=0)
        ctx = hk.QuestionContext(move, 0, 1, 1, 0, 2, 0.0, remaining_moves=(hk.Move(to_sq=2, from_sq=0), hk.Move(to_sq=3, from_sq=0)))
        self.assertAlmostEqual(cont(ctx), 0.4, places=5)
        self.assertEqual(cont(hk.QuestionContext(move, 0, 1, 1, 0, 0, 0.0)), 0.0)

    # {
    #   "責務": {"test_selector_with_learned_parts": "学習した判定器と継続価値で逐次選択が止まることを確かめる"},
    #   "処理": ["常に 0.9 を返す判定器で、先頭の候補が YES になることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_selector_with_learned_parts(self) -> None:
        model = _constant_model(0.9)
        moves = hk.canonical_order([hk.Move(to_sq=i, from_sq=0) for i in range(1, 5)])
        config = hk.SelectorConfig(threshold=lambda c: 0.5, continue_value=ln.learned_continue_value(model), deadline_ms=None)
        decision = hk.select_move(moves, model, config)
        self.assertEqual(decision.move, moves[0])
        self.assertEqual(len(decision.questions), 1)

    # {
    #   "責務": {"test_evaluate_policy_keys": "評価の集計が必要な項目を持つことを確かめる"},
    #   "処理": ["定数判定器で評価し、項目名を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_evaluate_policy_keys(self) -> None:
        positions = ln.synthetic_positions(3, seed=7)
        result = ln.evaluate_policy(positions, _constant_model(0.2), hk.SelectorConfig(deadline_ms=None), hk.ORDER_CANONICAL)
        self.assertEqual(set(result), {"mean_value", "avg_questions", "fallback_rate", "all_no_rate", "first_yes_rate"})

    # {
    #   "責務": {"test_synthetic_positions_are_seeded": "合成局面が seed で再現することを確かめる"},
    #   "処理": ["同じ seed で 2 回作り、一致を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_synthetic_positions_are_seeded(self) -> None:
        a = ln.synthetic_positions(3, seed=9)
        b = ln.synthetic_positions(3, seed=9)
        self.assertEqual([m for m, _, _ in a], [m for m, _, _ in b])


# {
#   "責務": {"LeagueTest": "League 登録、履歴チェックポイント、Expert I/F を確かめる"},
#   "処理": ["個体 ID、登録文書、履歴版の個体、保存、Expert の検証と証拠を検査する"],
#   "補足": ["一時ファイルは検査の後に消す"]
# }
class LeagueTest(unittest.TestCase):
    # {
    #   "責務": {"_search": "検査用の探索設定を作る"},
    #   "処理": ["固定の dict を返す"],
    #   "戻り値": "dict",
    #   "副作用": ["なし"]
    # }
    def _search(self) -> dict:
        return {"max_laps": 3, "max_questions": 200}

    # {
    #   "責務": {"test_participant_identity": "同じ設定は同じ ID、違う設定は別の ID になることを確かめる"},
    #   "処理": ["公式版と Pure 版の ID が違うこと、同じ個体の ID が一致することを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_participant_identity(self) -> None:
        participants = lg.hejkrfik_participants(self._search(), {"time": "fixed"})
        official, pure = participants[0], participants[1]
        self.assertNotEqual(official.participant_id(), pure.participant_id())
        again = lg.hejkrfik_participants(self._search(), {"time": "fixed"})
        self.assertEqual(official.participant_id(), again[0].participant_id())
        other = lg.hejkrfik_participants({"max_laps": 4}, {"time": "fixed"})
        self.assertNotEqual(official.participant_id(), other[0].participant_id())

    # {
    #   "責務": {"test_registry_document_and_validation": "登録文書の形式と不正な個体の拒否を確かめる"},
    #   "処理": ["header と行の field 数を見る", "kind が不正な個体で ValueError になることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_registry_document_and_validation(self) -> None:
        participants = lg.hejkrfik_participants(self._search(), {"time": "fixed"})
        document = lg.registry_document(participants)
        lines = document.strip().split("\n")
        self.assertEqual(lines[0], lg.REGISTRY_HEADER)
        self.assertEqual(len(lines), 1 + len(participants))
        self.assertTrue(all(len(line.split("\t")) == 9 for line in lines[1:]))
        bad = lg.Participant("unknown", "x", "full", "m", "1", "sha256:" + "0" * 64,
                             "sha256:" + "0" * 64, "sha256:" + "0" * 64)
        self.assertEqual(lg.validate_participant(bad), ["kind"])
        with self.assertRaises(ValueError):
            lg.registry_document([bad])

    # {
    #   "責務": {"test_historical_checkpoints_are_participants": "履歴チェックポイントが別の個体として登録されることを確かめる"},
    #   "処理": ["2 つの digest を渡し、個体が 2 件増えて ID が違うことを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_historical_checkpoints_are_participants(self) -> None:
        digests = [("sha256:" + "1" * 64, "run_a"), ("sha256:" + "2" * 64, "run_b")]
        participants = lg.hejkrfik_participants(self._search(), {"time": "fixed"}, checkpoints=digests)
        self.assertEqual(len(participants), 4)
        ids = {p.participant_id() for p in participants}
        self.assertEqual(len(ids), 4)

    # {
    #   "責務": {"test_save_historical_checkpoint": "学習済み判定器の checkpoint を保存し digest を返すことを確かめる"},
    #   "処理": ["少数局面で学習し、一時ディレクトリへ保存して、ファイルと digest の形を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["一時ファイルを作り、後で消す"]
    # }
    def test_save_historical_checkpoint(self) -> None:
        positions = ln.synthetic_positions(4, seed=11)
        _, net, _ = ln.train_accept_model(positions, epochs=5, seed=0)
        workdir = REPO / ".hejkrfik_test_tmp"
        workdir.mkdir(exist_ok=True)
        try:
            path = workdir / "hejkrfik_ckpt.pt"
            digest = lg.save_historical_checkpoint(path, net, "cpu", {"run": "test"})
            self.assertTrue(path.exists())
            self.assertTrue(digest.startswith("sha256:") and len(digest) == 71)
        finally:
            shutil.rmtree(workdir, ignore_errors=True)

    # {
    #   "責務": {"test_expert_reply_validation_and_evidence": "Expert 応答の検証と証拠の取り出し、判定器との混合を確かめる"},
    #   "処理": ["正しい応答は問題なし、確率の欠落は不足として見つける", "証拠は質問列と確率の対応になる", "証拠のある候補は混合値になる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_expert_reply_validation_and_evidence(self) -> None:
        reply = {
            "selected_move": "a", "question_sequence": ["a", "b"], "accept_probabilities": [0.2, 0.8],
            "rejected_candidates": ["a"], "stop_reason": hk.STOP_FIRST_YES, "question_count": 2,
            "order_method": "canonical", "is_fallback": False,
        }
        self.assertEqual(lg.validate_expert_reply(reply), [])
        broken = dict(reply)
        del broken["order_method"]
        self.assertEqual(lg.validate_expert_reply(broken), ["order_method"])
        evidence = lg.expert_evidence(reply)
        self.assertEqual(evidence, {"a": 0.2, "b": 0.8})
        move_b = hk.Move(to_sq=1, from_sq=0)
        model = lg.EvidenceAcceptModel(_constant_model(0.4), {move_b.label(): 0.8}, weight=0.5)
        ctx_b = hk.QuestionContext(move_b, 0, 1, 1, 0, 0, 0.0)
        self.assertAlmostEqual(model.accept_value(ctx_b), 0.5 * 0.4 + 0.5 * 0.8, places=5)
        move_c = hk.Move(to_sq=2, from_sq=0)
        ctx_c = hk.QuestionContext(move_c, 0, 1, 1, 0, 0, 0.0)
        self.assertAlmostEqual(model.accept_value(ctx_c), 0.4, places=5)


# {
#   "責務": {"ExtraLearnedTest": "後悔量、時間に応じた閾値、ベンチマーク枠を確かめる"},
#   "処理": ["後悔量の値、時間による閾値の緩和、事前登録の分割での評価の形を検査する"],
#   "補足": ["ベンチマークは小さい局面数で行う"]
# }
class ExtraLearnedTest(unittest.TestCase):
    # {
    #   "責務": {"test_counterfactual_regret": "後悔量が最良の代替との差になることを確かめる"},
    #   "処理": ["3 候補の教師値を決め、2 番目の候補を選んだ時の後悔量を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_counterfactual_regret(self) -> None:
        moves = hk.canonical_order([hk.Move(to_sq=i, from_sq=0) for i in (1, 2, 3)])
        teacher = {moves[0].label(): 0.2, moves[1].label(): 0.5, moves[2].label(): 0.9}
        decision = hk.select_move(moves, _constant_model(0.1), hk.SelectorConfig(max_laps=1, deadline_ms=None))
        self.assertIsNone(ln.counterfactual_report(moves, teacher, hk.Decision(None, hk.STOP_NO_MOVES, False, "canonical")))
        report = ln.counterfactual_report(moves, teacher, hk.Decision(moves[1], hk.STOP_FIRST_YES, False, "canonical"))
        self.assertAlmostEqual(report["chosen"], 0.5)
        self.assertAlmostEqual(report["best_alternative"], 0.9)
        self.assertAlmostEqual(report["regret"], 0.4)
        self.assertAlmostEqual(report["best_unseen_later"], 0.9)
        self.assertGreaterEqual(decision.laps, 1)

    # {
    #   "責務": {"test_time_relaxed_threshold": "期限の経過割合に応じて閾値が下がることを確かめる"},
    #   "処理": ["経過 0 と経過 1 で閾値を比べる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_time_relaxed_threshold(self) -> None:
        move = hk.Move(to_sq=1, from_sq=0)
        early = hk.QuestionContext(move, 0, 1, 1, 0, 0, 0.0)
        late = hk.QuestionContext(move, 0, 1, 1, 0, 0, 1.0)
        self.assertLess(hk.relaxed_threshold(0.5, late), hk.relaxed_threshold(0.5, early))
        self.assertGreaterEqual(hk.relaxed_threshold(0.0, late), 0.0)

    # {
    #   "責務": {"test_training_includes_second_lap": "学習データに 2 周目の質問が含まれ、周回の特徴が入ることを確かめる"},
    #   "処理": ["1 局面の候補数 n から、行数が 2n になることを見る", "2 周目の行の周回の特徴が 1 周目と違うことを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_training_includes_second_lap(self) -> None:
        moves = hk.canonical_order([hk.Move(to_sq=i, from_sq=0) for i in range(1, 5)])
        teacher = {m.label(): 0.5 for m in moves}
        features, labels = ln.build_samples([(moves, teacher, 1.0)], ln.LABEL_MIXED)
        self.assertEqual(features.shape[0], 2 * len(moves))
        self.assertEqual(labels.shape[0], 2 * len(moves))
        self.assertNotEqual(float(features[0][1]), float(features[len(moves)][1]))

    # {
    #   "責務": {"test_benchmark_split_and_metrics": "事前登録の分割でベンチマークが動き、指標が揃うことを確かめる"},
    #   "処理": ["小さい局面数で実行し、学習側と評価側の件数と指標の項目を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["torch を使う"]
    # }
    def test_benchmark_split_and_metrics(self) -> None:
        result = ln.run_benchmark(6, seed=4, epochs=10)
        self.assertEqual(result["train_count"] + result["test_count"], 6)
        self.assertIn(result["threshold"], ln.THRESHOLD_GRID)
        for key in ("canonical_fixed", "canonical_continue", "learned_order"):
            self.assertIn("avg_questions", result[key])


if __name__ == "__main__":
    unittest.main()
