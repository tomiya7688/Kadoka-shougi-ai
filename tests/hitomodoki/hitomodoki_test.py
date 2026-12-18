"""ヒトモドキ（Issue #315）の unittest。着手 ID・因果マスク・未来漏洩・非公開情報・KV キャッシュ・探索・manifest・リーグ・CLI。"""

from __future__ import annotations

import json
import math
import os
import random
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any, Dict

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

try:
    import torch
except ImportError:  # torch 未導入の環境では torch を使う検査だけを飛ばす。導入は install_backend.sh（Issue #428）
    torch = None

from hitomodoki import usi_tokens  # noqa: E402

if torch is not None:
    from hitomodoki import cli, diagnostics, expert_if, game_record, league, manifest, search, train as hm_train
    from learning_core import device as lc_device
    from learning_core.sequence import causal_mask

NEEDS_TORCH = unittest.skipIf(torch is None, "torch が未導入（Issue #428: install_backend.sh で導入）")
POOL = ["7g7f", "3c3d", "2g2f", "8c8d", "2f2e", "8d8e", "P*5e", "2e2d", "2c2d", "7f7e"]
BOARD_DIM = 6


# {
#   "責務": {"make_record": "乱数で小さな対局記録を作る（盤面と時間と評価も含む）"},
#   "処理": ["POOL から着手を選ぶ", "盤面・時間・評価を乱数で作る", "validate_record を通す"],
#   "引数": {"game_id": "対局 ID", "length": "手数", "seed": "乱数 seed", "black": "先手の AI ID", "white": "後手の AI ID"},
#   "戻り値": {"record": "検査済みの対局記録"}
# }
# {"責務": {"_to_list": "JSON に書けない numpy 配列を、リストへ変える"}, "処理": ["tolist を持つ値なら list にする"], "引数": {"value": "変換する値"}, "戻り値": {"list": "リスト"}, "エラー": {"TypeError": "変換できない型"}}
def _to_list(value: Any) -> Any:
    if hasattr(value, "tolist"):
        return value.tolist()
    raise TypeError(f"JSON にできない型です: {type(value)}")


def make_record(game_id: str, length: int, seed: int, black: str = "hitomodoki", white: str = "other") -> dict:
    rng = random.Random(seed)
    moves = [POOL[rng.randrange(len(POOL))] for _ in range(length)]
    raw = {
        "game_id": game_id,
        "moves": moves,
        "outcome": rng.choice([1, 0, -1]),
        "start_side": "black",
        "participants": {"black": black, "white": white},
        "boards": [[rng.random() for _ in range(BOARD_DIM)] for _ in range(length + 1)],
        "clock_ms": [rng.randrange(0, 20000) for _ in range(length)],
        "eval_cp": [rng.randrange(-900, 900) for _ in range(length + 1)],
        "private": {"black": {"hand": [1]}, "white": {"hand": [2, 3]}},
    }
    return game_record.validate_record(raw, BOARD_DIM)


def small_spec() -> object:
    return hm_train.make_spec(BOARD_DIM, width=16, depth=1, heads=2, max_len=64)


class UsiTokenTest(unittest.TestCase):
    # {"責務": {"test_round_trip": "盤上・成り・駒打ちの着手が ID と文字列の間で往復する"}, "処理": ["代表的な着手を ID にして戻す"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_round_trip(self) -> None:
        for usi in ["7g7f", "2b3a+", "P*5e", "R*1a", "9i1a"]:
            self.assertEqual(usi_tokens.move_id_to_usi(usi_tokens.parse_move_id(usi)), usi)

    # {"責務": {"test_ids_in_range": "全ての ID が語彙の範囲にあり、特殊トークンと衝突しない"}, "処理": ["最大と最小の着手を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_ids_in_range(self) -> None:
        self.assertEqual(usi_tokens.parse_move_id("1a1b"), (0 * 81 + 1) * 2)
        self.assertLess(usi_tokens.parse_move_id("9i9h+"), usi_tokens.MOVE_VOCAB)
        self.assertLess(usi_tokens.parse_move_id("R*9i"), usi_tokens.MOVE_VOCAB)
        self.assertEqual(usi_tokens.PAD_ID, usi_tokens.MOVE_VOCAB)
        self.assertEqual(usi_tokens.VOCAB_SIZE, usi_tokens.MOVE_VOCAB + 3)

    # {"責務": {"test_invalid_rejected": "終局の手や不正な文字列を拒否する"}, "処理": ["不正な文字列を入れて例外を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_invalid_rejected(self) -> None:
        for bad in ["", "resign", "7g7z", "P*5j", "7g7f++"]:
            with self.assertRaises(ValueError):
                usi_tokens.parse_move_id(bad)


@NEEDS_TORCH
class CausalAndLeakageTest(unittest.TestCase):
    # {"責務": {"setUp": "小さなモデルと対局を用意する"}, "処理": ["乱数を固定し、モデルと 1 局を作る"], "引数": {}, "戻り値": [], "エラー": {}}
    def setUp(self) -> None:
        torch.manual_seed(0)
        self.spec = small_spec()
        from learning_core.sequence import build_sequence_model

        self.model = build_sequence_model(self.spec).eval()
        self.record = make_record("g1", 8, seed=3)

    # {"責務": {"test_causal_mask_window": "因果マスクが窓の大きさどおりに真になる"}, "処理": ["全履歴と窓 2 のマスクを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_causal_mask_window(self) -> None:
        full = causal_mask(4)
        self.assertTrue(torch.equal(full, torch.tril(torch.ones(4, 4, dtype=torch.bool))))
        win = causal_mask(4, 2)
        self.assertFalse(bool(win[3, 0]))
        self.assertTrue(bool(win[3, 2]))
        self.assertTrue(torch.equal(causal_mask(4, 1), torch.eye(4, dtype=torch.bool)))

    # {"責務": {"test_no_future_token_leakage": "位置 p より後の着手を変えても、p 以前の出力は変わらない（全履歴・直近 N 手）"}, "処理": ["元の系列と後ろだけ変えた系列を通す", "p 以前の方策と価値の差を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_no_future_token_leakage(self) -> None:
        cond_names = ["full", "last_n"]
        for name in cond_names:
            cond = hm_train.condition(name)
            enc = game_record.encode_positions(self.record, cond.use_clock, cond.use_trace)
            changed = dict(enc)
            changed["tokens"] = np.array(enc["tokens"], copy=True)
            changed["tokens"][6:] = usi_tokens.parse_move_id("2c2d")
            batch_a = hm_train.collate([enc], cond, "cpu")
            batch_b = hm_train.collate([changed], cond, "cpu")
            with torch.no_grad():
                la, va = hm_train.forward_batch(self.model, batch_a, cond)
                lb, vb = hm_train.forward_batch(self.model, batch_b, cond)
            self.assertTrue(torch.allclose(la[0, :6], lb[0, :6], atol=1e-5), name)
            self.assertTrue(torch.allclose(va[0, :6], vb[0, :6], atol=1e-5), name)

    # {"責務": {"test_position_only_ignores_history": "現在盤面だけの条件では、過去の着手を変えても出力が変わらない"}, "処理": ["最初の手だけ変えた系列を通し、最後の位置の出力を比べる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_position_only_ignores_history(self) -> None:
        cond = hm_train.Condition("window_one_with_moves", 1, True, False, False)
        enc = game_record.encode_positions(self.record, cond.use_clock, cond.use_trace)
        changed = dict(enc)
        changed["tokens"] = np.array(enc["tokens"], copy=True)
        changed["tokens"][1] = usi_tokens.parse_move_id("2c2d")
        with torch.no_grad():
            la, _ = hm_train.forward_batch(self.model, hm_train.collate([enc], cond, "cpu"), cond)
            lb, _ = hm_train.forward_batch(self.model, hm_train.collate([changed], cond, "cpu"), cond)
        self.assertTrue(torch.allclose(la[0, 3:], lb[0, 3:], atol=1e-5))
        self.assertFalse(torch.allclose(la[0, 1], lb[0, 1], atol=1e-5))
        cut = hm_train.condition("position_only")
        self.assertFalse(cut.use_moves)

    # {"責務": {"test_hidden_information_not_used": "相手の非公開情報は観測と特徴量に入らない"}, "処理": ["相手の非公開情報を変えて、観測と特徴量が同じかを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_hidden_information_not_used(self) -> None:
        other = json.loads(json.dumps(self.record, default=_to_list))
        other["private"] = {"black": {"hand": [1]}, "white": {"hand": [9, 9, 9]}}
        obs = game_record.observation(self.record, "black")
        self.assertEqual(obs["own_private"], {"hand": [1]})
        self.assertNotIn("white", json.dumps(obs, default=_to_list))
        a = game_record.encode_positions(self.record, True, True)
        b = game_record.encode_positions(other, True, True)
        self.assertTrue(np.array_equal(a["extra"], b["extra"]))
        self.assertTrue(np.array_equal(a["tokens"], b["tokens"]))

    # {"責務": {"test_partial_history_fallback": "履歴を切り詰めた局面（現在盤面だけを含む）でも有限な出力を返す"}, "処理": ["手数 0 の切り出しと途中の切り出しを評価する"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_partial_history_fallback(self) -> None:
        cond = hm_train.condition("full")
        for k in [0, 3, 8]:
            cut = game_record.truncate_record(self.record, k)
            enc = game_record.encode_positions(cut, cond.use_clock, cond.use_trace)
            with torch.no_grad():
                logits, value = hm_train.forward_batch(self.model, hm_train.collate([enc], cond, "cpu"), cond)
            self.assertTrue(torch.isfinite(logits).all())
            self.assertTrue(torch.isfinite(value).all())
        with self.assertRaises(ValueError):
            game_record.truncate_record(self.record, 9)

    # {"責務": {"test_own_league_only": "リーグ学習は自分の対局だけを使い、participants が無い行は拒否する"}, "処理": ["他 AI の対局を混ぜて抽出する", "participants が無い行で例外を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_own_league_only(self) -> None:
        rows = [make_record("mine", 3, 1), make_record("theirs", 3, 2, black="x", white="y")]
        kept = game_record.own_league_records(rows, "hitomodoki")
        self.assertEqual([r["game_id"] for r in kept], ["mine"])
        with self.assertRaises(ValueError):
            game_record.own_league_records([{"game_id": "bad"}], "hitomodoki")


@NEEDS_TORCH
class IncrementalAndSearchTest(unittest.TestCase):
    # {"責務": {"test_kv_cache_matches_full": "KV キャッシュの逐次推論が全系列の一括推論と一致する（全条件）"}, "処理": ["各条件で 1 局を逐次と一括で比べる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_kv_cache_matches_full(self) -> None:
        from learning_core.sequence import build_sequence_model

        torch.manual_seed(1)
        spec = small_spec()
        model = build_sequence_model(spec).eval()
        record = make_record("kv", 10, seed=7)
        device = lc_device.resolve_device("cpu")
        for name in hm_train.CONDITIONS:
            result = diagnostics.incremental_matches_full(model, record, hm_train.condition(name), device)
            self.assertLess(result["max_abs_diff"], 1e-4, name)
            self.assertEqual(result["positions"], 11.0)

    # {"責務": {"test_fork_independent": "分岐した葉は、元の局面の状態を壊さない"}, "処理": ["1 手分岐して進め、元の局面で別の手を進めた結果と、単独で進めた結果が一致する"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_fork_independent(self) -> None:
        from learning_core.sequence import build_sequence_model

        torch.manual_seed(2)
        spec = small_spec()
        model = build_sequence_model(spec).eval()
        record = make_record("fork", 4, seed=9)
        device = lc_device.resolve_device("cpu")
        cond = hm_train.condition("full")
        root = search.SequenceSession(model, cond, device)
        root.reset(record["boards"][0], "black", record["eval_cp"][0])
        root.push(record["moves"][0], record["boards"][1], record["clock_ms"][0], record["eval_cp"][1])
        child = root.fork()
        child.push("2g2f", record["boards"][2], 10, 0)
        direct = search.SequenceSession(model, cond, device)
        direct.reset(record["boards"][0], "black", record["eval_cp"][0])
        direct.push(record["moves"][0], record["boards"][1], record["clock_ms"][0], record["eval_cp"][1])
        a, _ = root.push(record["moves"][1], record["boards"][2], 10, 0)
        b, _ = direct.push(record["moves"][1], record["boards"][2], 10, 0)
        self.assertTrue(np.allclose(a, b, atol=1e-5))

    # {"責務": {"test_legal_distribution_rules": "合法手の分布は空を拒否し、同点は ID の小さい順にする"}, "処理": ["空の候補と同点の並びを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_legal_distribution_rules(self) -> None:
        logits = np.zeros(usi_tokens.MOVE_VOCAB)
        dist = search.legal_distribution(logits, [30, 10, 20])
        self.assertEqual([i for i, _ in dist], [10, 20, 30])
        with self.assertRaises(ValueError):
            search.legal_distribution(logits, [])

    # {"責務": {"test_choose_move_states": "中止・終局・通常の結果を区別する"}, "処理": ["各状態で status を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_choose_move_states(self) -> None:
        self.assertEqual(search.choose_move([(5, 0.5)], cancelled=True)["status"], "cancelled")
        self.assertEqual(search.choose_move([])["status"], "terminal")
        self.assertEqual(search.choose_move([(5, 0.5), (6, 0.5)])["move_id"], 5)

    # {"責務": {"test_root_prior_and_side": "評価の重みが 0 なら方策の順序のまま、手番の反転で符号が変わる"}, "処理": ["事前分布の順序と value_for_root を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_root_prior_and_side(self) -> None:
        dist = [(1, 0.7), (2, 0.2), (3, 0.1)]
        prior = search.root_prior(dist, {3: 900.0}, weight=0.0)
        self.assertEqual([i for i, _ in prior], [1, 2, 3])
        boosted = search.root_prior(dist, {3: 900.0}, weight=5.0, temperature=100.0)
        self.assertEqual(boosted[0][0], 3)
        self.assertEqual(search.value_for_root(0.4, "black", "white"), -0.4)
        self.assertEqual(search.value_for_root(0.4, "black", "black"), 0.4)
        self.assertTrue(search.should_deepen(0.9))
        self.assertEqual(search.uncertainty([(1, 1.0)]), 0.0)

    # {"責務": {"test_latency_benchmarks_run": "文脈ごとの遅さと探索の葉の遅さの測定が値を返す"}, "処理": ["長さ別の測定と葉の測定を実行する"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_latency_benchmarks_run(self) -> None:
        from learning_core.sequence import build_sequence_model

        torch.manual_seed(3)
        model = build_sequence_model(small_spec()).eval()
        records = [make_record(f"b{i}", 6, seed=i) for i in range(3)]
        device = lc_device.resolve_device("cpu")
        rows = diagnostics.long_context_benchmark(model, records, hm_train.condition("full"), device, [2, 4], repeat=1)
        self.assertEqual(len(rows), 2)
        leaf = diagnostics.search_latency(model, records[0], hm_train.condition("full"), device, branches=2)
        self.assertGreater(leaf["cache_ms_per_leaf"], 0.0)
        self.assertGreater(leaf["recompute_ms_per_leaf"], 0.0)


@NEEDS_TORCH
class TrainingTest(unittest.TestCase):
    # {"責務": {"test_each_condition_trains": "5 条件すべてが学習でき、損失が有限になる（GPU が無ければ CPU）"}, "処理": ["小さな記録で各条件を学習する", "損失と使ったデバイスを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_each_condition_trains(self) -> None:
        records = [make_record(f"t{i}", 6, seed=i) for i in range(4)]
        spec = small_spec()
        device = lc_device.resolve_device()
        for name in hm_train.CONDITIONS:
            model, history, used = hm_train.train(records, hm_train.condition(name), spec, epochs=1, seed=0, device=device)
            self.assertIn(used, ("cpu", "gpu"))
            self.assertTrue(np.isfinite(history[-1]["policy_loss"]))
            metrics = hm_train.evaluate(model, records, hm_train.condition(name), device)
            self.assertGreaterEqual(metrics["top1"], 0.0)
            self.assertLessEqual(metrics["top1"], 1.0)

    # {"責務": {"test_training_reduces_loss": "同じ対局を繰り返すと、学習で次の着手の損失が下がる"}, "処理": ["学習の前後で評価の NLL を比べる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_training_reduces_loss(self) -> None:
        records = [make_record(f"r{i}", 8, seed=20 + i) for i in range(3)]
        cond = hm_train.condition("full")
        spec = small_spec()
        device = lc_device.resolve_device("cpu")
        from learning_core.sequence import build_sequence_model

        torch.manual_seed(0)
        before = hm_train.evaluate(build_sequence_model(spec).eval(), records, cond, device)["nll"]
        model, _, _ = hm_train.train(records, cond, spec, epochs=8, lr=5e-3, seed=0, device=device, dropout_p=0.0)
        after = hm_train.evaluate(model, records, cond, device)["nll"]
        self.assertLess(after, before)

    # {"責務": {"test_history_diagnostics": "履歴のシャッフルと切り詰めの診断が値を返す"}, "処理": ["診断関数を実行し、キーを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_history_diagnostics(self) -> None:
        records = [make_record(f"d{i}", 6, seed=40 + i) for i in range(3)]
        spec = small_spec()
        device = lc_device.resolve_device("cpu")
        cond = hm_train.condition("full")
        model, _, _ = hm_train.train(records, cond, spec, epochs=1, seed=0, device=device)
        shuffled = diagnostics.history_shuffle_test(model, records, cond, device, seed=1)
        self.assertIn("delta_top1", shuffled)
        curve = diagnostics.truncation_curve(model, records, cond, device, [1, 2, 6])
        self.assertEqual(sorted(curve), [1, 2, 6])

    # {"責務": {"test_pretrain_own_only": "事前学習は自分の対局だけで行い、他 AI だけの記録では拒否する"}, "処理": ["自分の対局で事前学習し、他 AI だけでは例外にする"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_pretrain_own_only(self) -> None:
        mine = [make_record(f"p{i}", 5, seed=60 + i) for i in range(2)]
        theirs = [make_record(f"q{i}", 5, seed=70 + i, black="x", white="y") for i in range(2)]
        spec = small_spec()
        cond = hm_train.condition("full")
        device = lc_device.resolve_device("cpu")
        model, history, _ = hm_train.pretrain_own("hitomodoki", mine + theirs, cond, spec, epochs=1, device=device)
        self.assertEqual(len(history), 1)
        with self.assertRaises(ValueError):
            hm_train.pretrain_own("hitomodoki", theirs, cond, spec, epochs=1, device=device)
        result = diagnostics.pretrain_experiment("hitomodoki", mine + theirs, cond, spec, epochs=1, device=device)
        self.assertIn("pretrained", result)


@NEEDS_TORCH
class LeagueAndRegistryTest(unittest.TestCase):
    # {"責務": {"test_league_cycle_own_only": "リーグの周回は自分の対局だけで学習し、採用か保留を報告する"}, "処理": ["他 AI の対局を混ぜて 1 周回する", "報告の対局数と決定を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_league_cycle_own_only(self) -> None:
        rows = [make_record(f"L{i}", 5, seed=80 + i) for i in range(6)] + [
            make_record("X", 5, seed=99, black="x", white="y")
        ]
        result = league.run_league_cycle("hitomodoki", rows, hm_train.condition("full"), small_spec(), epochs=1, device=lc_device.resolve_device("cpu"))
        report = result["report"]
        self.assertEqual(report["own_games"], 6)
        self.assertEqual(report["train_games"] + report["holdout_games"], 6)
        self.assertIn(report["decision"], ("adopt", "keep"))

    # {"責務": {"test_league_loop_and_rules": "周回を重ね、採用の規則と自分の対局が無い場合の拒否を確かめる"}, "処理": ["2 周回を回す", "採用の規則を確かめ、対局が無い時は例外にする"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_league_loop_and_rules(self) -> None:
        cycles = [[make_record(f"c{c}{i}", 5, seed=100 + 10 * c + i) for i in range(4)] for c in range(2)]
        out = league.run_league_loop("hitomodoki", cycles, hm_train.condition("full"), small_spec(), epochs=1, device=lc_device.resolve_device("cpu"))
        self.assertEqual(len(out["reports"]), 2)
        base = {"top1": 0.5, "nll": 2.0, "value_mse": 0.1, "positions": 10.0}
        better = {"top1": 0.5, "nll": 1.5, "value_mse": 0.1, "positions": 10.0}
        worse_top1 = {"top1": 0.4, "nll": 1.5, "value_mse": 0.1, "positions": 10.0}
        self.assertEqual(league.decide_adoption(base, better), "adopt")
        self.assertEqual(league.decide_adoption(base, worse_top1), "keep")
        with self.assertRaises(ValueError):
            league.run_league_cycle("nobody", cycles[0], hm_train.condition("full"), small_spec(), epochs=1, device=lc_device.resolve_device("cpu"))

    # {"責務": {"test_manifest_and_separation": "公式 manifest は検査を通り、汎用 Preset は別 ID でヒトモドキの語を含まない"}, "処理": ["両 manifest を検査し、語の混入と learning_core からの参照を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_manifest_and_separation(self) -> None:
        spec = small_spec()
        official = manifest.official_manifest(spec)
        generic = manifest.generic_preset_manifest(spec)
        self.assertEqual(manifest.validate_manifest(official), [])
        self.assertEqual(manifest.validate_manifest(generic), [])
        self.assertNotEqual(official["id"], generic["id"])
        self.assertNotIn("ヒトモドキ", json.dumps(generic, ensure_ascii=False))
        self.assertEqual(official["config"]["author"], "Tomiya")
        bad = dict(official, learning="sometimes", extra_key=1)
        problems = manifest.validate_manifest(bad)
        self.assertTrue(any("learning" in p for p in problems))
        self.assertTrue(any("未知の項目" in p for p in problems))
        learning_core_dir = REPO_ROOT / "tools" / "learning_core"
        for path in learning_core_dir.glob("*.py"):
            self.assertNotIn("hitomodoki", path.read_text(encoding="utf-8"), path.name)

    # {"責務": {"test_expert_response": "メリースライム向けの返却が JSON になり、必要な項目を持つ"}, "処理": ["方策と履歴の差から返却を作り、JSON を読み戻す"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_expert_response(self) -> None:
        full = np.zeros(usi_tokens.MOVE_VOCAB, dtype=np.float32)
        position = np.zeros(usi_tokens.MOVE_VOCAB, dtype=np.float32)
        ids = [usi_tokens.parse_move_id(u) for u in ["7g7f", "2g2f", "P*5e"]]
        full[ids[0]] = 2.0
        position[ids[2]] = 2.0
        response = expert_if.make_expert_response("g", ids, full, position, 0.2, [0, 100, None, -300])
        data = json.loads(response.to_json())
        self.assertEqual(data["schema"], "kadoka.sequence_expert.v1")
        self.assertEqual(data["candidates"][0], "7g7f")
        self.assertGreater(data["history_sensitive_score"], 0.0)
        self.assertEqual(data["important_events"], [1])
        for key in ["policy", "value", "candidates", "sequence_confidence", "important_events", "history_sensitive_score", "estimated_gain"]:
            self.assertIn(key, data)

    # {"責務": {"test_participant_registration": "League の参加者記録が sha256 の ID を持ち、設定が変わると ID も変わる"}, "処理": ["同じ設定で 2 回作り、設定を変えて比べる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_participant_registration(self) -> None:
        a = manifest.participant_entry("1.0.0", "sha256:" + "0" * 64, {"budget": 1}, {"ms": 100})
        b = manifest.participant_entry("1.0.0", "sha256:" + "0" * 64, {"budget": 1}, {"ms": 100})
        c = manifest.participant_entry("1.0.0", "sha256:" + "0" * 64, {"budget": 2}, {"ms": 100})
        self.assertEqual(a["id"], b["id"])
        self.assertNotEqual(a["id"], c["id"])
        self.assertTrue(a["id"].startswith("sha256:"))
        self.assertEqual(a["family"], "hitomodoki")


@NEEDS_TORCH
class CliTest(unittest.TestCase):
    # {"責務": {"test_cli_writes_report": "CLI が自分の対局だけで 5 条件の結果を JSON に書く"}, "処理": ["games.jsonl を作り、CLI を実行して JSON を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_cli_writes_report(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            games = Path(tmp) / "games.jsonl"
            rows = []
            for i in range(4):
                rec = make_record(f"cli{i}", 4, seed=200 + i)
                rec["private"] = {}
                rows.append(rec)
            rows.append(make_record("other", 4, seed=300, black="x", white="y"))
            games.write_text("\n".join(json.dumps(r, ensure_ascii=False, default=_to_list) for r in rows) + "\n", encoding="utf-8")
            out = Path(tmp) / "report.json"
            ckpt = Path(tmp) / "ckpt"
            code = cli.main(
                ["--games", str(games), "--self-id", "hitomodoki", "--epochs", "1", "--device", "cpu",
                 "--out", str(out), "--checkpoint-dir", str(ckpt), "--time-control", '{"ms": 1000}']
            )
            self.assertEqual(code, 0)
            report = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual(sorted(report["conditions"]), sorted(hm_train.CONDITIONS))
            self.assertIn("history_shuffle", report["conditions"]["full"])
            registry = report["conditions"]["full"]["registry"]
            self.assertTrue(registry["id"].startswith("sha256:"))
            self.assertTrue(registry["model_hash"].startswith("sha256:"))
            state, spec, name = hm_train.load_checkpoint(ckpt / "full.pt")
            self.assertEqual(name, "full")
            self.assertEqual(spec.policy_dim, usi_tokens.MOVE_VOCAB)
            self.assertIn("tok.weight", state)
            bad = cli.main(["--games", str(games), "--self-id", "hitomodoki", "--out", str(out), "--time-control", "[1]"])
            self.assertEqual(bad, 2)


@NEEDS_TORCH
class NativeTest(unittest.TestCase):
    # {"責務": {"_lib": "AVX2 カーネルを環境変数の場所から読む。無ければ失敗させる（黙って飛ばさない）"}, "処理": ["環境変数を読み、読み込む"], "引数": {}, "戻り値": {"lib": "ctypes のライブラリ"}, "エラー": {"AssertionError": "環境変数が無い"}}
    def _lib(self) -> object:
        from hitomodoki import native

        self.assertIn(native.SIMD_ENV, os.environ, "ctest が KADOKA_HITOMODOKI_SIMD を設定する必要があります")
        return native.load_simd()

    # {"責務": {"test_board_codes_expand": "圧縮した盤の符号が one-hot と持ち駒の特徴量に展開される"}, "処理": ["符号の列から検査済みの記録を作り、マスの one-hot と持ち駒を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_board_codes_expand(self) -> None:
        codes = [0] * 81
        codes[0] = 28
        codes[80] = 1
        hands = [2] + [0] * 6 + [0] * 7
        features = game_record.board_features(codes + hands)
        self.assertEqual(features.shape, (game_record.BOARD_FEATURE_DIM,))
        self.assertEqual(float(features[0 * 29 + 28]), 1.0)
        self.assertEqual(float(features[80 * 29 + 1]), 1.0)
        self.assertAlmostEqual(float(features[81 * 29]), 2.0 / game_record.HAND_SCALE)
        record = {
            "game_id": "codes",
            "moves": ["7g7f"],
            "outcome": 1,
            "participants": {"black": "a", "white": "b"},
            "board_codes": [codes + hands, codes + hands],
            "clock_ms": [5],
        }
        checked = game_record.validate_record(record, 0)
        self.assertEqual(len(checked["boards"]), 2)

    # {"責務": {"test_gemv_and_attention_match_torch": "AVX2 の行列ベクトル積と注意が torch の式と一致する"}, "処理": ["乱数の重みと入力で gemv と注意を計算し、torch と比べる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_gemv_and_attention_match_torch(self) -> None:
        from hitomodoki import native

        lib = self._lib()
        rng = np.random.default_rng(5)
        w = rng.standard_normal((37, 21)).astype(np.float32)
        x = rng.standard_normal(21).astype(np.float32)
        b = rng.standard_normal(37).astype(np.float32)
        ref = torch.nn.functional.linear(torch.from_numpy(x), torch.from_numpy(w), torch.from_numpy(b)).numpy()
        self.assertLess(float(np.max(np.abs(native.gemv(lib, w, x, b) - ref))), 1e-4)
        heads, length, dh = 3, 7, 5
        q = rng.standard_normal((heads, dh)).astype(np.float32)
        k = rng.standard_normal((heads, length, dh)).astype(np.float32)
        v = rng.standard_normal((heads, length, dh)).astype(np.float32)
        scale = 1.0 / math.sqrt(dh)
        scores = torch.einsum("hd,hsd->hs", torch.from_numpy(q), torch.from_numpy(k)) * scale
        att = torch.einsum("hs,hsd->hd", scores.softmax(dim=-1), torch.from_numpy(v)).numpy()
        got = native.attention(lib, q, k, v, scale)
        self.assertLess(float(np.max(np.abs(got - att))), 1e-4)

    # {"責務": {"test_simd_step_matches_torch": "AVX2 経路の 1 手の step が torch の step と一致する（全履歴・直近 N 手）"}, "処理": ["同じモデルで両経路の局面を進め、方策と価値の差を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_simd_step_matches_torch(self) -> None:
        from hitomodoki import native, search
        from learning_core.sequence import build_sequence_model

        lib = self._lib()
        torch.manual_seed(11)
        spec = small_spec()
        model = build_sequence_model(spec).eval()
        record = make_record("simd", 12, seed=17)
        device = lc_device.resolve_device("cpu")
        for name in ["full", "last_n", "position_only"]:
            cond = hm_train.condition(name)
            torch_session = search.SequenceSession(model, cond, device)
            simd_session = search.SequenceSession(model, cond, device, native.SimdStep(model, lib))
            a, va = torch_session.reset(record["boards"][0], "black", record["eval_cp"][0])
            b, vb = simd_session.reset(record["boards"][0], "black", record["eval_cp"][0])
            worst = float(np.max(np.abs(a - b)))
            for i, usi in enumerate(record["moves"], start=1):
                a, va = torch_session.push(usi, record["boards"][i], record["clock_ms"][i - 1], record["eval_cp"][i])
                b, vb = simd_session.push(usi, record["boards"][i], record["clock_ms"][i - 1], record["eval_cp"][i])
                worst = max(worst, float(np.max(np.abs(a - b))))
                self.assertLess(abs(va - vb), 1e-4, name)
            self.assertLess(worst, 1e-4, name)

    # {"責務": {"test_position_tool_rules": "局面ツールが合法手を返し、不正な着手を拒否する"}, "処理": ["平手の合法手数、着手後の手番、不正な着手の応答を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_position_tool_rules(self) -> None:
        from hitomodoki import native

        self._lib()
        tool = native.PositionTool()
        try:
            info = tool.send("reset")
            self.assertEqual(len(info["legal"]), 30)
            self.assertEqual(len(native.board_codes_of(info)), game_record.BOARD_CODE_LEN)
            info = tool.send("move 7g7f")
            self.assertEqual(info["side"], "white")
            self.assertIn("3c3d", info["legal"])
            with self.assertRaises(RuntimeError):
                tool.send("move 9z9z")
        finally:
            tool.close()

    # {"責務": {"test_selfplay_own_games": "このモデル同士の対局が、盤の符号つきで生成され、検査を通る"}, "処理": ["小さなモデルで 2 局作り、検査と対局者を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_selfplay_own_games(self) -> None:
        from hitomodoki import native, selfplay
        from learning_core.sequence import build_sequence_model

        lib = self._lib()
        torch.manual_seed(3)
        spec_real = hm_train.make_spec(game_record.BOARD_FEATURE_DIM, width=16, depth=1, heads=2, max_len=64)
        model = build_sequence_model(spec_real).eval()
        tool = native.PositionTool()
        try:
            records = selfplay.generate_games("hitomodoki", model, hm_train.condition("full"), lib, tool, 2, seed=1, max_ply=12)
        finally:
            tool.close()
        self.assertEqual(len(records), 2)
        for raw in records:
            checked = game_record.validate_record(raw, 0)
            self.assertEqual(checked["participants"], {"black": "hitomodoki", "white": "hitomodoki"})
            self.assertIn(checked["outcome"], game_record.OUTCOMES)
            self.assertEqual(len(checked["boards"]), len(checked["moves"]) + 1)
            self.assertLessEqual(len(checked["moves"]), 12)

    # {"責務": {"test_gemv_benchmark": "行列ベクトル積の測定が動き、torch と同じ値を返す"}, "処理": ["方策の大きさで測る", "最大の差を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_gemv_benchmark(self) -> None:
        from hitomodoki import native

        lib = self._lib()
        result = native.benchmark_gemv(lib, usi_tokens.MOVE_VOCAB, 64, repeat=2)
        self.assertLess(result["max_abs_diff"], 1e-3)
        self.assertGreater(result["simd_ms"], 0.0)
        self.assertGreater(result["torch_ms"], 0.0)


@NEEDS_TORCH
class LegalPolicyTest(unittest.TestCase):
    # {"責務": {"LegalPolicyTest": "方策は合法手の中で学習・評価し、新しい対局は学習に入らない（保留）ことを確かめる"}, "処理": ["合法手を付けた記録を作る", "教師の位置と合法手の対応、評価の値、保留の分け方を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def _record_with_legal(self, game_id: str, length: int, seed: int) -> dict:
        rec = make_record(game_id, length, seed=seed)
        rng = random.Random(seed)
        legal = []
        for i in range(length + 1):
            ids = [usi_tokens.parse_move_id(u) for u in POOL]
            if i < length:
                target = usi_tokens.parse_move_id(rec["moves"][i])
                ids = [target] + [x for x in ids if x != target][: 2 + rng.randrange(3)]
            legal.append(ids)
        rec["legal"] = legal
        return rec

    # {"責務": {"test_legal_target_index": "教師の着手は合法手の列の中の位置として表せる"}, "処理": ["encode_positions の legal_target で合法手から取り出す", "一致を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_legal_target_index(self) -> None:
        rec = self._record_with_legal("lt", 6, seed=11)
        enc = hm_train.encode_positions(rec, False, False)
        for i in range(6):
            self.assertEqual(int(rec["legal"][i][enc["legal_target"][i]]), int(enc["policy_target"][i]))
        self.assertEqual(int(enc["legal_target"][6]), -1)

    # {"責務": {"test_legal_metrics_and_loss": "合法手だけの評価と損失が有限で、教師の位置を指す"}, "処理": ["小さなモデルで evaluate と losses を呼ぶ", "legal の指標が含まれ、値が有限であることを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_legal_metrics_and_loss(self) -> None:
        from learning_core.sequence import build_sequence_model

        torch.manual_seed(1)
        spec = small_spec()
        model = build_sequence_model(spec).eval()
        cond = hm_train.condition("full")
        recs = [self._record_with_legal("m1", 5, seed=21), self._record_with_legal("m2", 7, seed=22)]
        metrics = hm_train.evaluate(model, recs, cond, lc_device.resolve_device("cpu"))
        for key in ("top1", "nll", "top1_all", "nll_all", "value_mse"):
            self.assertTrue(math.isfinite(metrics[key]), key)
        self.assertGreater(metrics["nll"], 0.0)
        batch = hm_train.collate([hm_train.encode_positions(r, False, False) for r in recs], cond, "cpu")
        with torch.no_grad():
            logits, value = hm_train.forward_batch(model, batch, cond)
            policy_loss, _ = hm_train.losses(logits, value, batch)
        self.assertTrue(math.isfinite(float(policy_loss)))

    # {"責務": {"test_fresh_holdout_excludes_training": "新しい対局の保留は学習に使わず、過去の対局は学習に入る"}, "処理": ["過去 2 局と新しい 5 局で run_fresh_cycle を呼ぶ", "保留が新しい局の 1/5、学習が残りと過去の局であることを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_fresh_holdout_excludes_training(self) -> None:
        spec = small_spec()
        cond = hm_train.condition("full")
        pool = [self._record_with_legal(f"p{i}", 4, seed=30 + i) for i in range(2)]
        fresh = [self._record_with_legal(f"f{i}", 4, seed=40 + i) for i in range(5)]
        for r in pool + fresh:
            r["participants"] = {"black": "hitomodoki", "white": "hitomodoki"}
        result = league.run_fresh_cycle("hitomodoki", pool, fresh, cond, spec, None, epochs=1, seed=0, device=lc_device.resolve_device("cpu"))
        report = result["report"]
        self.assertEqual(report["holdout_games"], 1)
        self.assertEqual(report["train_games"], 2 + 4)
        self.assertIn(report["decision"], ("adopt", "keep"))


class TargetTest(unittest.TestCase):
    # {"責務": {"TargetTest": "駒割り・終局の結果・先読みの目標が、決めた点数どおりになることを確かめる"}, "処理": ["既知の符号と点数で駒割りを求める", "終局の結果と目標の確率を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}

    # {"責務": {"test_material_balance": "先手の盤と持ち駒、後手の持ち駒の点を正しく足し引きする"}, "処理": ["先手の歩 1 枚（盤）は +1、先手の歩 2 枚（持ち駒）は +2、後手の飛（持ち駒）は -10"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_material_balance(self) -> None:
        from hitomodoki import targets

        codes = [1] + [0] * 80 + [2, 0, 0, 0, 0, 0, 0] + [0, 0, 0, 0, 0, 0, 1]
        self.assertAlmostEqual(targets.material_balance(codes), 1.0 + 2.0 - 10.0)
        white_pawn = [0] * 81 + [0] * 14
        white_pawn[0] = 15
        self.assertAlmostEqual(targets.material_balance(white_pawn), -1.0)

    # {"責務": {"test_terminal_result": "勝者と敗者の番号から、指した側の結果を返す"}, "処理": ["先手が勝つ・後手が勝つ・終局なしの 3 つを確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_terminal_result(self) -> None:
        from hitomodoki import targets

        self.assertEqual(targets.terminal_result({"winner": 1}, targets.BLACK), 1)
        self.assertEqual(targets.terminal_result({"winner": 2}, targets.BLACK), -1)
        self.assertEqual(targets.terminal_result({"loser": 2}, targets.BLACK), 1)
        self.assertEqual(targets.terminal_result({}, targets.WHITE), 0)

    # {"責務": {"test_search_policy_prefers_capture_and_mate": "駒割りで得する手と詰みの手の確率が高くなり、和は 1 になる"}, "処理": ["偽の局面ツールで、指す手ごとの盤と結果を決める", "目標の確率の順序（詰み > 駒取り > 何もしない）と和を確かめる"], "引数": {}, "戻り値": [], "エラー": {}}
    def test_search_policy_prefers_capture_and_mate(self) -> None:
        from hitomodoki import targets

        base_board = [0] * 81
        base_board[0] = 1  # 先手の歩
        base_board[1] = 15  # 後手の歩
        base_hands = [0] * 14
        captured_board = list(base_board)
        captured_board[1] = 0
        captured_hands = list(base_hands)
        captured_hands[0] = 1  # 先手が後手の歩を取った
        after = {
            "7g7f": {"board": base_board, "hands": base_hands},
            "2g2f": {"board": captured_board, "hands": captured_hands},
            "1i1h": {"board": base_board, "hands": base_hands, "winner": 1},
        }

        class FakeTool:
            # {"責務": {"FakeTool": "指す手の結果を決まった表で返す局面ツールの代役"}, "処理": ["move では表の局面を返し、undo は何もしない"], "引数": {}, "戻り値": [], "エラー": {}}
            def send(self, command: str) -> Dict[str, Any]:
                if command.startswith("move "):
                    info = dict(after[command[5:]])
                    info["side"] = "white"
                    return info
                return {}

        info = {"side": "black", "legal": ["7g7f", "2g2f", "1i1h"], "board": base_board, "hands": base_hands}
        prior = {targets.parse_move_id(u): 1 / 3 for u in info["legal"]}
        probs = targets.search_policy(FakeTool(), info, prior)
        self.assertAlmostEqual(sum(probs), 1.0, places=6)
        self.assertGreater(probs[1], probs[0])
        self.assertGreater(probs[2], probs[1])
        self.assertEqual(targets.pick_index([0.0, 1.0], 0.5), 1)


if __name__ == "__main__":
    unittest.main()
