"""グラフ・ニューラルネット（GNN）の検査（標準ライブラリの unittest と torch を使う）。Issue #266。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))

import torch  # noqa: E402

from learning_core.models import (  # noqa: E402
    KINDS,
    GNNPV,
    ModelSpec,
    build_model,
    count_parameters,
    edge_adjacency,
    grid_adjacency,
)


# {
#   "責務": {"GNNModelTest": "GNN の隣接行列、出力の形、勾配、パラメータ数の帯を確かめる"},
#   "処理": ["隣接行列の行和と近傍数を確認する", "出力の形と勾配を確認する", "CNN・Transformer と同じ帯のパラメータ数か確認する"],
#   "補足": ["期待値は 3×3 と 4×4 の盤で手計算する"]
# }
class GNNModelTest(unittest.TestCase):
    # {"責務": {"test_grid_adjacency_rows_sum_to_one": "隣接行列の各行の和が 1 になる"}, "処理": ["3×3 の盤で行和を確認する"], "戻り値": []}
    def test_grid_adjacency_rows_sum_to_one(self) -> None:
        adj = grid_adjacency(3, 3)
        self.assertEqual(tuple(adj.shape), (9, 9))
        self.assertTrue(torch.allclose(adj.sum(dim=1), torch.ones(9)))

    # {"責務": {"test_grid_adjacency_neighbour_counts": "中央・角・辺の節点の近傍数（自分を含む）を確かめる"}, "処理": ["中央は 9、角は 4、辺は 6 の非零を数える"], "戻り値": []}
    def test_grid_adjacency_neighbour_counts(self) -> None:
        adj = grid_adjacency(3, 3)
        self.assertEqual(int((adj[4] > 0).sum()), 9)
        self.assertEqual(int((adj[0] > 0).sum()), 4)
        self.assertEqual(int((adj[1] > 0).sum()), 6)
        self.assertAlmostEqual(float(adj[0, 0]), 0.25)
        self.assertAlmostEqual(float(adj[4, 4]), 1.0 / 9.0)

    # {"責務": {"test_grid_adjacency_rejects_empty_board": "盤の大きさが 0 の時は ValueError になる"}, "処理": ["h=0 で呼ぶ"], "戻り値": []}
    def test_grid_adjacency_rejects_empty_board(self) -> None:
        with self.assertRaises(ValueError):
            grid_adjacency(0, 3)

    # {"責務": {"test_forward_shapes": "方策と価値の形が Transformer と同じになる"}, "処理": ["4×4 の 3 面入力を 2 件流す", "logits と value の形を確認する"], "戻り値": []}
    def test_forward_shapes(self) -> None:
        spec = ModelSpec("gnn", (3, 4, 4), 10, width=16, depth=2, heads=4)
        model = build_model(spec)
        self.assertIsInstance(model, GNNPV)
        logits, value = model(torch.zeros(2, 3 * 4 * 4))
        self.assertEqual(tuple(logits.shape), (2, 10))
        self.assertEqual(tuple(value.shape), (2,))
        self.assertTrue(bool((value.abs() <= 1.0).all()))

    # {"責務": {"test_gradient_reaches_embedding": "損失の勾配が入力の埋め込みまで届く"}, "処理": ["方策と価値の和で後ろ向き伝播する", "埋め込みの勾配が 0 でないことを確認する"], "戻り値": []}
    def test_gradient_reaches_embedding(self) -> None:
        torch.manual_seed(0)
        spec = ModelSpec("gnn", (2, 3, 3), 5, width=8, depth=2)
        model = build_model(spec)
        logits, value = model(torch.rand(4, 2 * 3 * 3))
        (logits.sum() + value.sum()).backward()
        self.assertGreater(float(model.embed.weight.grad.abs().sum()), 0.0)

    # {"責務": {"test_neighbours_only_are_used": "隣接しない節点の入力は 1 層の伝播に届かない"}, "処理": ["伝播の 1 層だけの GNN を作る", "角の入力を変えても、遠い角の節点の値は変わらないことを確認する"], "戻り値": []}
    def test_neighbours_only_are_used(self) -> None:
        torch.manual_seed(0)
        spec = ModelSpec("gnn", (1, 4, 4), 4, width=8, depth=1)
        model = build_model(spec).eval()
        adj = model.adj
        self.assertEqual(float(adj[0, 15]), 0.0)
        base = torch.zeros(1, 16)
        changed = base.clone()
        changed[0, 0] = 1.0
        z0 = model.embed(base.reshape(1, 16, 1))
        z1 = model.embed(changed.reshape(1, 16, 1))
        m0 = torch.matmul(adj, torch.relu(model.messages[0](z0)))
        m1 = torch.matmul(adj, torch.relu(model.messages[0](z1)))
        self.assertTrue(torch.allclose(m0[0, 15], m1[0, 15]))
        self.assertFalse(torch.allclose(m0[0, 1], m1[0, 1]))

    # {"責務": {"test_parameter_band_matches_transformer": "同じ ModelSpec で GNN と Transformer のパラメータ数が同じ帯に入る"}, "処理": ["同じ width・depth で両方の重み数を数える", "比が 0.5 から 2.0 の間か確認する"], "戻り値": [], "補足": ["比較の帯は、比が 0.5 から 2.0 の間に入ることとする"]}
    def test_parameter_band_matches_transformer(self) -> None:
        spec_gnn = ModelSpec("gnn", (3, 8, 8), 64, width=64, depth=4, heads=4)
        spec_tr = ModelSpec("transformer", (3, 8, 8), 64, width=64, depth=4, heads=4)
        n_gnn = count_parameters(build_model(spec_gnn))
        n_tr = count_parameters(build_model(spec_tr))
        ratio = n_gnn / n_tr
        self.assertGreaterEqual(ratio, 0.5)
        self.assertLessEqual(ratio, 2.0)

    # {"責務": {"test_edge_adjacency_rows_sum_to_one": "辺の一覧から作った隣接行列の各行の和が 1 になる"}, "処理": ["4 節点の道（0-1-2-3）で行和を確認する"], "戻り値": []}
    def test_edge_adjacency_rows_sum_to_one(self) -> None:
        adj = edge_adjacency(4, [(0, 1), (1, 2), (2, 3)])
        self.assertEqual(tuple(adj.shape), (4, 4))
        self.assertTrue(torch.allclose(adj.sum(dim=1), torch.ones(4)))

    # {"責務": {"test_edge_adjacency_is_symmetric_with_self_loops": "辺は両向きに入り、自分自身も含む"}, "処理": ["道の辺 (1, 2) の両向きと自己ループの値を確認する", "辺のない組の値が 0 のままか確認する"], "戻り値": []}
    def test_edge_adjacency_is_symmetric_with_self_loops(self) -> None:
        adj = edge_adjacency(4, [(0, 1), (1, 2), (2, 3)])
        self.assertAlmostEqual(float(adj[1, 2]), float(adj[2, 1]))
        self.assertAlmostEqual(float(adj[1, 2]), 1.0 / 3.0)
        self.assertAlmostEqual(float(adj[0, 0]), 0.5)
        self.assertEqual(float(adj[0, 3]), 0.0)

    # {"責務": {"test_edge_adjacency_without_edges_is_identity": "辺が無い時は自己ループだけの単位行列になる"}, "処理": ["空の辺一覧で 3 節点の隣接を作り、単位行列と比べる"], "戻り値": []}
    def test_edge_adjacency_without_edges_is_identity(self) -> None:
        adj = edge_adjacency(3, [])
        self.assertTrue(torch.allclose(adj, torch.eye(3)))

    # {"責務": {"test_edge_adjacency_rejects_bad_input": "節点数が 0 の時と、範囲外の辺の時に ValueError になる"}, "処理": ["節点数 0 を拒否する", "端が範囲外の辺を拒否する"], "戻り値": []}
    def test_edge_adjacency_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            edge_adjacency(0, [])
        with self.assertRaises(ValueError):
            edge_adjacency(3, [(0, 3)])
        with self.assertRaises(ValueError):
            edge_adjacency(3, [(-1, 1)])

    # {"責務": {"test_kinds_include_gnn": "gnn が種類の一覧と build_model に入っている"}, "処理": ["KINDS に gnn があることを確認する", "未知の種類は ValueError になることを確認する"], "戻り値": []}
    def test_kinds_include_gnn(self) -> None:
        self.assertIn("gnn", KINDS)
        with self.assertRaises(ValueError):
            build_model(ModelSpec("unknown", (1, 2, 2), 3))


if __name__ == "__main__":
    unittest.main()
