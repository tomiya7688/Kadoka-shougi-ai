"""効率的な系列ミキサーの比較枠（Issue #248）の検査（標準ライブラリの unittest と torch を使う）。"""

from __future__ import annotations

import contextlib
import io
import math
import sys
import unittest
from pathlib import Path

import torch

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "efficient_sequence"))

import efficient_sequence as es  # noqa: E402


# {
#   "責務": {"EfficientSequenceTest": "候補の因果性・基準実装との一致・manifest の検査・計測の動作を確かめる"},
#   "処理": ["因果性を全 backend で確かめる", "区間処理を素直な dense 実装と比べる", "manifest の不正を拒否する", "小さな計測を通す"],
#   "補足": ["dense 実装は、マスクを全体に書いた素直な式で、区間処理と同じ答えになることを基準にする"]
# }
class EfficientSequenceTest(unittest.TestCase):
    # {"責務": {"_qkv": "頭ごとの q・k・v を乱数で作る"}, "処理": ["(1, 2, T, 4) の正規分布を 3 つ作る"], "引数": {"t": "系列長", "seed": "乱数の seed"}, "戻り値": {"q,k,v": "(1, 2, T, 4)"}}
    @staticmethod
    def _qkv(t: int, seed: int = 0) -> tuple:
        g = torch.Generator().manual_seed(seed)
        return tuple(torch.randn(1, 2, t, 4, generator=g) for _ in range(3))

    # {
    #   "責務": {"test_causality_all_backends": "未来の入力を変えても、過去の出力が変わらないことを全 backend で確かめる"},
    #   "処理": ["T=21 の入力を作り、位置 10 以降だけを乱す", "位置 0 から 9 の出力が一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_causality_all_backends(self) -> None:
        torch.manual_seed(1)
        for backend in es.BACKENDS:
            with self.subTest(backend=backend):
                manifest = es.make_manifest(backend, {"d_model": 8, "heads": 2, "chunk_size": 8, "pool_size": 8})
                mixer = es.build_mixer(manifest).eval()
                x = torch.randn(2, 21, 8)
                y1 = mixer(x)
                x2 = x.clone()
                x2[:, 10:] += torch.randn(2, 11, 8)
                y2 = mixer(x2)
                self.assertEqual(tuple(y1.shape), (2, 21, 8))
                self.assertTrue(torch.allclose(y1[:, :10], y2[:, :10], atol=1e-5))

    # {
    #   "責務": {"test_chunked_matches_dense": "区間処理の chunked attention が、区間内マスクを書いた dense 実装と一致することを確かめる"},
    #   "処理": ["T=21、区間 8 で比べる", "同じ区間で因果的なマスクを作り softmax を取る"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_chunked_matches_dense(self) -> None:
        t, chunk = 21, 8
        q, k, v = self._qkv(t)
        idx = torch.arange(t)
        allow = (idx[None, :] <= idx[:, None]) & ((idx[None, :] // chunk) == (idx[:, None] // chunk))
        scores = (q @ k.transpose(-1, -2)) / math.sqrt(4)
        dense = torch.softmax(scores.masked_fill(~allow, float("-inf")), dim=-1) @ v
        self.assertTrue(torch.allclose(es.chunked_causal_attention(q, k, v, chunk), dense, atol=1e-5))

    # {
    #   "責務": {"test_memory_matches_dense": "要約つき attention が、要約と区間内の過去を全部書いた dense 実装と一致することを確かめる"},
    #   "処理": [
    #     "区間 j の要約は区間内の k と v の平均にする",
    #     "質問 t は、区間 j < t // P の要約と、同じ区間で t 以前の値を見る",
    #     "1 つの softmax にまとめて比べる"
    #   ],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_memory_matches_dense(self) -> None:
        t, p = 21, 8
        q, k, v = self._qkv(t, seed=3)
        blocks = (t + p - 1) // p
        sk = torch.stack([k[:, :, j * p : (j + 1) * p].mean(dim=2) for j in range(blocks)], dim=2)
        sv = torch.stack([v[:, :, j * p : (j + 1) * p].mean(dim=2) for j in range(blocks)], dim=2)
        keys = torch.cat([sk, k], dim=2)
        vals = torch.cat([sv, v], dim=2)
        qi = torch.arange(t)
        si = torch.arange(blocks)
        allow_sum = si[None, :] < (qi[:, None] // p)
        si_tok = torch.arange(t)
        allow_loc = (si_tok[None, :] <= qi[:, None]) & ((si_tok[None, :] // p) == (qi[:, None] // p))
        allow = torch.cat([allow_sum, allow_loc], dim=1)
        scores = (q @ keys.transpose(-1, -2)) / math.sqrt(4)
        dense = torch.softmax(scores.masked_fill(~allow, float("-inf")), dim=-1) @ vals
        self.assertTrue(torch.allclose(es.memory_compressed_attention(q, k, v, p), dense, atol=1e-5))

    # {
    #   "責務": {"test_linear_matches_loop": "累積和の linear attention が、位置ごとの素直な和と一致することを確かめる"},
    #   "処理": ["位置ごとに k と v の和を作って答えを出す", "累積和の結果と比べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_linear_matches_loop(self) -> None:
        t = 9
        q, k, v = self._qkv(t, seed=5)
        pq, pk = torch.nn.functional.elu(q) + 1, torch.nn.functional.elu(k) + 1
        expect = []
        for i in range(t):
            kv = torch.einsum("nhsd,nhse->nhde", pk[:, :, : i + 1], v[:, :, : i + 1])
            ks = pk[:, :, : i + 1].sum(dim=2)
            num = torch.einsum("nhd,nhde->nhe", pq[:, :, i], kv)
            den = torch.einsum("nhd,nhd->nh", pq[:, :, i], ks).unsqueeze(-1)
            expect.append(num / (den + 1e-6))
        expect_t = torch.stack(expect, dim=2)
        self.assertTrue(torch.allclose(es.causal_linear_attention(q, k, v), expect_t, atol=1e-5))

    # {
    #   "責務": {"test_manifest_rejects_invalid": "manifest の不正な値と未知の項目を拒否することを確かめる"},
    #   "処理": ["backend・learning・kind・config・heads の不正を 1 件ずつ作る", "ValueError になることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_manifest_rejects_invalid(self) -> None:
        base = es.make_manifest("linear").to_dict()
        bad_cases = [
            {**base, "backend": "transformer-xl"},
            {**base, "learning": "none"},
            {**base, "kind": "official_reference"},
            {**base, "id": "Sequence Linear"},
            {**base, "compatible_games": []},
            {**base, "config": {**base["config"], "heads": 5}},
            {**base, "config": {**base["config"], "chunk_size": 0}},
            {**base, "config": {**base["config"], "model_name": "x"}},
            {k: v for k, v in base.items() if k != "version"},
        ]
        for record in bad_cases:
            with self.subTest(record=record):
                with self.assertRaises(ValueError):
                    es.TechniqueManifest.from_dict(record)

    # {
    #   "責務": {"test_backend_swap_only_changes_backend": "manifest の backend だけを変えて、対応するミキサーに差し替わることを確かめる"},
    #   "処理": ["全 backend の manifest から層を作る", "recurrent だけ DiagonalRecurrentMixer、それ以外は AttentionMixer になることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_backend_swap_only_changes_backend(self) -> None:
        for backend in es.BACKENDS:
            with self.subTest(backend=backend):
                manifest = es.make_manifest(backend)
                mixer = es.build_mixer(manifest)
                if backend == "recurrent":
                    self.assertIsInstance(mixer, es.DiagonalRecurrentMixer)
                else:
                    self.assertIsInstance(mixer, es.AttentionMixer)
                    self.assertEqual(mixer.backend, backend)
                record = manifest.to_dict()
                self.assertEqual(es.TechniqueManifest.from_dict(record), manifest)

    # {
    #   "責務": {"test_select_backend_rules": "採用判定が不安定な候補を除き、同点の中で最も速い候補を選ぶことを確かめる"},
    #   "処理": ["精度と時間を固定した 3 件を作る", "不安定な 1 件を混ぜる", "期待する採用と除外を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_select_backend_rules(self) -> None:
        results = [
            {"backend": "softmax", "accuracy": 0.90, "finite_step_ratio": 1.0, "latency_ms_fwd_bwd": 50.0},
            {"backend": "linear", "accuracy": 0.89, "finite_step_ratio": 1.0, "latency_ms_fwd_bwd": 10.0},
            {"backend": "chunked", "accuracy": 0.50, "finite_step_ratio": 1.0, "latency_ms_fwd_bwd": 5.0},
            {"backend": "memory", "accuracy": 0.99, "finite_step_ratio": 0.9, "latency_ms_fwd_bwd": 1.0},
        ]
        decision = es.select_backend(results)
        self.assertEqual(decision["selected"], "linear")
        self.assertEqual(decision["eligible"], ["linear", "softmax"])
        self.assertEqual(decision["excluded_unstable"], ["memory"])
        self.assertIsNone(es.select_backend([])["selected"])

    # {
    #   "責務": {"test_measure_smoke": "小さな設定で全 backend を計測し、有限で妥当な値が出ることを確かめる"},
    #   "処理": ["系列長 12、3 ステップで計測する", "学習が全部有限であること・CPU では peak が None であることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_measure_smoke(self) -> None:
        device = torch.device("cpu")
        for backend in es.BACKENDS:
            with self.subTest(backend=backend):
                manifest = es.make_manifest(backend, {"d_model": 8, "heads": 2, "layers": 1, "chunk_size": 4, "pool_size": 4})
                result = es.measure_backend(manifest, 12, 4, 3, 8, 16, 0, device, repeats=1)
                self.assertEqual(result["finite_step_ratio"], 1.0)
                self.assertTrue(0.0 <= result["accuracy"] <= 1.0)
                self.assertIsNone(result["peak_memory_bytes"])
                self.assertGreater(result["estimated_intermediate_elements"], 0)
                self.assertGreater(result["param_count"], 0)
                self.assertTrue(math.isfinite(result["latency_ms_fwd_bwd"]))

    # {
    #   "責務": {"test_estimate_scaling": "中間要素数の見積もりが、理論どおりの伸び方と大小関係になることを確かめる"},
    #   "処理": ["T を 64 と 128 にして比の伸び方を見る", "既定の設定で T=1024 の大小関係を見る", "切り上げの割り切れない T を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_estimate_scaling(self) -> None:
        def estimate(backend: str, seq_len: int, batch: int = 1) -> int:
            return es.estimate_intermediate_elements(es.make_manifest(backend), seq_len, batch)

        for backend, ratio in (("softmax", 4), ("linear", 2), ("chunked", 2), ("recurrent", 2)):
            with self.subTest(backend=backend):
                self.assertEqual(estimate(backend, 128), ratio * estimate(backend, 64))
        self.assertEqual(estimate("softmax", 16, batch=3), 3 * 4 * 16 * 16)
        long = {backend: estimate(backend, 1024) for backend in es.BACKENDS}
        self.assertGreater(long["softmax"], long["memory"])
        self.assertGreater(long["memory"], long["chunked"])
        self.assertGreater(long["softmax"], long["linear"])
        # 割り切れない系列長は、区間の倍数に切り上げて数える（chunk 16 で T=17 は 32 件分）。
        self.assertEqual(estimate("chunked", 17), 4 * 32 * 16)

    # {
    #   "責務": {"test_main_writes_json": "コマンド行の入口が 0 で終わり、結果の JSON を出すことを確かめる"},
    #   "処理": ["softmax 1 件を小さく計測する", "終了コードと出力に results があることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_main_writes_json(self) -> None:
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            code = es.main(["--backends", "softmax", "--seq-len", "8", "--steps", "2", "--batch", "4", "--eval-batch", "8", "--device", "cpu"])
        self.assertEqual(code, 0)
        self.assertIn('"results"', buffer.getvalue())


if __name__ == "__main__":
    unittest.main()
