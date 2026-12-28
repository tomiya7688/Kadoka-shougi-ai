"""ヒヒル（Issue #402）の文脈・位置符号・診断・比較実験・段階・王者・ベンチマーク・Dashboard の試験。"""

import sys
import unittest
from pathlib import Path

import torch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from hihiru.benchmark import benchmark  # noqa: E402
from hihiru.dashboard import render_dashboard  # noqa: E402
from hihiru.experiments import (compare_variants, context_variants, load_long_range_suite,  # noqa: E402
                                matched_ablation_specs, positional_variants, run_long_range_suite, suite_delta)
from hihiru.features import CONTEXT_DIM, IN_SHAPE, encode_sfen  # noqa: E402
from hihiru.tiers import PARTICIPANTS, RatingEntry, champions, choose_move  # noqa: E402
from learning_core.hybrid_models import HybridSpec, build_hybrid, count_parameters, head_diversity  # noqa: E402


# {"責務": {"_small": "試験用の小さな設定を作る"}, "処理": ["既定を上書きして HybridSpec を作る"], "引数": {"kwargs": "上書き"}, "戻り値": {"spec": "HybridSpec"}}
def _small(**kwargs) -> HybridSpec:
    base = dict(in_shape=IN_SHAPE, policy_dim=10, cnn_blocks=1, cnn_channels=16, dim=16, attn_layers=2, heads=2,
                context_dim=CONTEXT_DIM, context="global_token")
    base.update(kwargs)
    return HybridSpec(**base)


# {"責務": {"_Game": "手が 0・1・2 の 1 手で終わる試験用の Adapter。手 2 は相手の負け"}, "フィールド": {}}
class _Game:
    # {"責務": {"legal_moves": "開始局面だけ 3 手を返す"}, "処理": ["終局後は空"], "引数": {"p": "局面"}, "戻り値": {"moves": "手の列"}}
    def legal_moves(self, p):
        return [0, 1, 2] if p == -1 else []

    # {"責務": {"play": "手の番号を次の局面にする"}, "処理": ["手を返す"], "引数": {"p": "局面", "m": "手"}, "戻り値": {"next": "局面"}}
    def play(self, p, m):
        return m

    # {"責務": {"encode": "固定の入力行を返す"}, "処理": ["開始局面の符号化"], "引数": {"p": "局面"}, "戻り値": {"row": "入力行"}}
    def encode(self, p):
        return encode_sfen("4k4/9/9/9/9/9/9/9/4K4 b - 1")

    # {"責務": {"action_index": "手の番号をそのまま返す"}, "処理": ["返す"], "引数": {"p": "局面", "m": "手"}, "戻り値": {"index": "番号"}}
    def action_index(self, p, m):
        return m

    # {"責務": {"terminal_value": "局面 2 は手番側の負け"}, "処理": ["2 なら -1"], "引数": {"p": "局面"}, "戻り値": {"value": "価値か None"}}
    def terminal_value(self, p):
        return -1.0 if p == 2 else None


# {"責務": {"HihiruTest": "Issue #402 の追加部分を確かめる"}, "フィールド": {}}
class HihiruTest(unittest.TestCase):
    # {"責務": {"test_perspective": "先後を反転した局面が同じ面になることを確かめる"}, "処理": ["点対称の先手番と後手番を符号化して比べる"], "引数": {}, "戻り値": []}
    def test_perspective(self):
        black = encode_sfen("4k4/9/9/9/9/9/2P6/9/4K4 b G2p 1")
        white = encode_sfen("4k4/9/6p2/9/9/9/9/9/4K4 w g2P 1")
        self.assertTrue(torch.equal(black[:28 * 81 + 14], white[:28 * 81 + 14]))
        self.assertEqual((float(black[-2]), float(white[-2])), (0.0, 1.0))

    # {"責務": {"test_context_and_validation": "文脈値が出力に届き、不正な組は拒否されることを確かめる"}, "処理": ["3 通りの文脈で持駒だけ違う入力を比べる"], "引数": {}, "戻り値": []}
    def test_context_and_validation(self):
        rows = torch.stack([encode_sfen(f"4k4/9/9/9/9/9/9/9/4K4 b {h} 1") for h in ("-", "R")])
        for name, spec in context_variants(_small()).items():
            torch.manual_seed(0)
            logits, _ = build_hybrid(spec).eval()(rows)
            self.assertEqual(bool(torch.allclose(logits[0], logits[1])), name == "none", name)
        with self.assertRaises(ValueError):
            _small(mode="cnn_only")
        with self.assertRaises(ValueError):
            _small(context="broadcast", context_dim=0)

    # {"責務": {"test_relative_bias_and_maps": "相対位置バイアスに勾配が届き、注意マップが確率になり本体の計算と一致することを確かめる"}, "処理": ["relative の勾配を見る", "マップの行和と形を見る", "層を手順どおり適用した結果と forward_tokens を比べる"], "引数": {}, "戻り値": []}
    def test_relative_bias_and_maps(self):
        torch.manual_seed(0)
        model = build_hybrid(_small(pos="relative")).eval()
        x = torch.randn(2, 28 * 81 + CONTEXT_DIM)
        (model.forward_tokens(x) * torch.randn(2, 82, 16)).sum().backward()
        self.assertGreater(float(model.rel_bias.grad.abs().sum()), 0.0)
        maps = model.attention_maps(x)
        self.assertEqual([tuple(m.shape) for m in maps], [(2, 2, 81, 81)] * 2)
        self.assertTrue(torch.allclose(maps[0].sum(-1), torch.ones(2, 2, 81), atol=1e-5))
        self.assertTrue(0.0 <= head_diversity(maps[0]) <= 1.0)
        self.assertEqual(head_diversity(torch.ones(1, 2, 81, 81) / 81), 0.0)
        with torch.no_grad():
            z = model._embed_tokens(x)
            mask = model._attention_mask(2, 82)
            for layer in model.encoder.layers:
                z = layer(z, src_mask=mask)
            self.assertTrue(torch.allclose(model.norm(z), model.forward_tokens(x), atol=1e-4))

    # {"責務": {"test_compare_and_matching": "重み数を揃えた 3 条件と位置符号の比較が同じ順序で再現することを確かめる"}, "処理": ["重み数の差が小さいことを見る", "比較を 2 回実行して同じ結果を確かめる"], "引数": {}, "戻り値": []}
    def test_compare_and_matching(self):
        specs = matched_ablation_specs(_small(cnn_blocks=2))
        counts = {k: count_parameters(build_hybrid(s)) for k, s in specs.items()}
        for mode in ("cnn_only", "attention_only"):
            self.assertLess(abs(counts[mode] - counts["hybrid"]) / counts["hybrid"], 0.25, counts)
        self.assertEqual(set(positional_variants(_small())), {"learned", "file_rank", "relative", "none"})
        torch.manual_seed(1)
        data = (torch.randn(8, 28 * 81 + CONTEXT_DIM), torch.randint(0, 10, (8,)), torch.randint(0, 3, (8,)))
        first = compare_variants(specs, data, data, batch_size=4)
        self.assertEqual(first, compare_variants(specs, data, data, batch_size=4))

    # {"責務": {"test_long_range_suite": "課題集が 7 分類を持ち、採点と差が出ることを確かめる"}, "処理": ["正解する選択器と何も返さない選択器を採点する"], "引数": {}, "戻り値": []}
    def test_long_range_suite(self):
        items = load_long_range_suite()
        self.assertEqual(len({i["category"] for i in items}), 7)
        answers = {i["sfen"]: sorted(i["expected"])[0] for i in items}
        good, bad = run_long_range_suite(answers.get), run_long_range_suite(lambda sfen: None)
        self.assertEqual((good["total"], bad["total"], suite_delta(good, bad)["total"]), (1.0, 0.0, 1.0))
        for item in items:
            self.assertEqual(encode_sfen(item["sfen"]).shape[0], 28 * 81 + CONTEXT_DIM)

    # {"責務": {"test_tiers": "3 段階の選択・取消・空候補・同点・終局を確かめる"}, "処理": ["全て 0 の方策で同点を作る", "各段階と停止理由を見る"], "引数": {}, "戻り値": []}
    def test_tiers(self):
        model = build_hybrid(_small())
        with torch.no_grad():
            for p in model.policy.parameters():
                p.zero_()
        game = _Game()
        self.assertEqual(choose_move(model, game, -1).move, 0)
        self.assertEqual(choose_move(model, game, -1, "integrated").move, 2)
        self.assertEqual(choose_move(model, game, -1, "full", search=lambda p, priors, c: 1).move, 1)
        self.assertEqual(choose_move(model, game, 0).stop_reason, "no_legal_moves")
        self.assertEqual(choose_move(model, game, -1, cancelled=lambda: True).stop_reason, "cancelled")
        with self.assertRaises(ValueError):
            choose_move(model, game, -1, "full")

    # {"責務": {"test_champions_and_participants": "参加者 ID と王者の区分を確かめる"}, "処理": ["融合以外と別装置が除かれることを見る"], "引数": {}, "戻り値": []}
    def test_champions_and_participants(self):
        self.assertEqual(len(PARTICIPANTS), 8)
        entry = lambda p, tier, rating, ms, hw="gtx1080": RatingEntry(p, "v", tier, "1s", hw, rating, ms)
        fast = entry("pure_cnn_global_attention_v1", "raw", 1500, 2.0)
        full = entry("hihiru_hybrid_v1", "full", 1800, 20.0)
        result = champions([fast, full, entry("pure_local_cnn_v1", "raw", 3000, 1.0),
                            entry("hihiru_hybrid_v1", "full", 3000, 1.0, "cpu")], "1s", "gtx1080", 5.0)
        self.assertEqual(list(result.values()), [fast, full, fast])

    # {"責務": {"test_benchmark_and_dashboard": "batch1/8/32 の値と Dashboard の表示を確かめる"}, "処理": ["小さな設定を測る", "HTML の表示語と未計測を確かめる"], "引数": {}, "戻り値": []}
    def test_benchmark_and_dashboard(self):
        spec = _small()
        record = benchmark(spec, batches=(1, 8, 32), repeats=1)
        self.assertEqual(list(record["batches"]), ["1", "8", "32"])
        self.assertTrue(all(v is not None and v > 0 for v in record["components"].values()))
        page = render_dashboard(spec, {"benchmark": record, "attention": [1 / 81] * 81, "query_square": 40})
        for text in ("attention diagnostic", "HybridGain", "batch 32", "未計測"):
            self.assertIn(text, page)


if __name__ == "__main__":
    unittest.main()
