"""yuki_checkpoint.py（版管理）と yuki_bench.py（固定局面）と yuki_same_compute.py（同一 compute）を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_bench as bench  # noqa: E402
import yuki_checkpoint as ckpt  # noqa: E402
import yuki_same_compute as same  # noqa: E402
from yuki_nnue import Network, save_network  # noqa: E402


# {
#   "責務": {"make_network_file": "テスト用の重みファイルを作る"},
#   "処理": ["小さい Network を作る", "指定のパスへ保存する"],
#   "引数": {"path": "保存先", "bias": "出力バイアス"},
#   "戻り値": {"path": "保存したパス"}
# }
def make_network_file(path: Path, bias: int = 0) -> Path:
    network = Network(feature_count=3, hidden_size=2, qa=127, feature_weights=[[10, -5], [0, 20], [7, 7]],
                      feature_bias=[1, 2], output_weights=[3, -2], output_bias=bias)
    save_network(network, path)
    return path


class CheckpointTest(unittest.TestCase):
    # {
    #   "責務": {"test_add_chain_and_verify": "版の追加・親の指定・verify の正常系を確かめる"},
    #   "処理": ["初版を追加する", "親を指定して次版を追加する", "verify が問題なしを返すことを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_add_chain_and_verify(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            root = folder / "ckpt"
            first = make_network_file(folder / "a.json", bias=1)
            second = make_network_file(folder / "b.json", bias=2)
            ckpt.add_version(root, first, "v0001", "none", "初版")
            meta = ckpt.add_version(root, second, "v0002", "v0001", "次版")
            self.assertEqual(meta["parent"], "v0001")
            self.assertEqual(ckpt.read_index(root), ["v0001", "v0002"])
            self.assertEqual(ckpt.verify_versions(root), [])

    # {
    #   "責務": {"test_rejects_duplicate_missing_parent_and_tamper": "重複・親の不在・版名の不正・改ざんを拒否することを確かめる"},
    #   "処理": ["同じ版名を拒否する", "存在しない親を拒否する", "版名の形式を拒否する", "network.json の改ざんを verify が検出する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_rejects_duplicate_missing_parent_and_tamper(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            root = folder / "ckpt"
            net = make_network_file(folder / "a.json")
            ckpt.add_version(root, net, "v1", "none", "")
            with self.assertRaises(ckpt.CheckpointError):
                ckpt.add_version(root, net, "v1", "v1", "")
            with self.assertRaises(ckpt.CheckpointError):
                ckpt.add_version(root, net, "v2", "missing", "")
            with self.assertRaises(ckpt.CheckpointError):
                ckpt.add_version(root, net, "../bad", "v1", "")
            text = (root / "v1" / "network.json").read_text(encoding="utf-8")
            (root / "v1" / "network.json").write_text(text.replace("[1, 2]", "[1, 3]", 1), encoding="utf-8")
            problems = ckpt.verify_versions(root)
            self.assertTrue(any("sha256" in problem for problem in problems))

    # {
    #   "責務": {"test_main_list_and_verify": "CLI の list と verify の終了コードを確かめる"},
    #   "処理": ["add・list・verify を順に実行する", "改ざん後の verify が 3 を返すことを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_main_list_and_verify(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            root = folder / "ckpt"
            net = make_network_file(folder / "a.json")
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ckpt.main(["add", "--root", str(root), "--network", str(net), "--version", "v1", "--parent", "none"]), 0)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(ckpt.main(["list", "--root", str(root)]), 0)
            self.assertEqual(out.getvalue().strip(), "v1")
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ckpt.main(["verify", "--root", str(root)]), 0)
            (root / "v1" / "network.json").write_text("{}", encoding="utf-8")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(ckpt.main(["verify", "--root", str(root)]), 3)


class BenchTest(unittest.TestCase):
    # {
    #   "責務": {"test_benchmark_report_fields_and_hash": "固定局面の報告の項目と、出力ハッシュの再現性を確かめる"},
    #   "処理": ["局面を書いて読む", "2 回ベンチマークして同じハッシュになることを確かめる", "符号一致率の対象件数を確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_benchmark_report_fields_and_hash(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            net = make_network_file(folder / "n.json")
            positions = folder / "p.jsonl"
            rows = [
                {"id": "a", "features": [0], "label": 100},
                {"id": "b", "features": [1, 2], "label": -150},
                {"id": "c", "features": [], "label": 5},
            ]
            positions.write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
            loaded = bench.load_positions(positions, 3)
            first = bench.benchmark(net, loaded, 50)
            second = bench.benchmark(net, loaded, 50)
            self.assertEqual(first["output_sha256"], second["output_sha256"])
            self.assertEqual(first["positions"], 3)
            self.assertEqual(first["sign_judged"], 2)
            self.assertEqual(first["format"], bench.BENCH_FORMAT)

    # {
    #   "責務": {"test_rejects_bad_positions": "局面の id 重複・範囲外の特徴・閾値の不正を拒否することを確かめる"},
    #   "処理": ["id 重複を拒否する", "範囲外の特徴を拒否する", "min_abs=0 を拒否する"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_rejects_bad_positions(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            net = make_network_file(folder / "n.json")
            dup = folder / "dup.jsonl"
            dup.write_text('{"id":"a","features":[],"label":1}\n{"id":"a","features":[],"label":2}\n', encoding="utf-8")
            with self.assertRaises(bench.BenchError):
                bench.load_positions(dup, 3)
            out_of_range = folder / "range.jsonl"
            out_of_range.write_text('{"id":"a","features":[9],"label":1}\n', encoding="utf-8")
            with self.assertRaises(bench.BenchError):
                bench.load_positions(out_of_range, 3)
            with self.assertRaises(bench.BenchError):
                bench.benchmark(net, [{"id": "x", "features": [], "label": 1}], 0)


class SameComputeTest(unittest.TestCase):
    # {
    #   "責務": {"test_mismatch_is_rejected": "compute が一致しないとき判定しないことを確かめる"},
    #   "処理": ["A と B の compute.json を書く", "node_limit だけを変える", "check_same_compute が例外を出すことを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_mismatch_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            a = folder / "a"
            b = folder / "b"
            a.mkdir()
            b.mkdir()
            base = {"format": same.COMPUTE_FORMAT, "node_limit": 10000, "hash_mb": 16, "threads": 1}
            (a / "compute.json").write_text(json.dumps(base), encoding="utf-8")
            (b / "compute.json").write_text(json.dumps(dict(base, node_limit=20000)), encoding="utf-8")
            with self.assertRaises(same.ComputeError):
                same.check_same_compute(a, b)
            (b / "compute.json").write_text(json.dumps(base), encoding="utf-8")
            self.assertEqual(same.check_same_compute(a, b)["node_limit"], 10000)

    # {
    #   "責務": {"test_main_returns_invalid_on_mismatch": "CLI が compute の不一致を終了コード 3 で返すことを確かめる"},
    #   "処理": ["不一致の compute を置く", "main を実行する", "終了コードが 3 であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {"none": "なし"}
    # }
    def test_main_returns_invalid_on_mismatch(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            a = folder / "a"
            b = folder / "b"
            a.mkdir()
            b.mkdir()
            (a / "compute.json").write_text(json.dumps({"format": same.COMPUTE_FORMAT, "node_limit": 1, "hash_mb": 1, "threads": 1}), encoding="utf-8")
            (b / "compute.json").write_text(json.dumps({"format": same.COMPUTE_FORMAT, "node_limit": 2, "hash_mb": 1, "threads": 1}), encoding="utf-8")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(same.main(["--before-dir", str(a), "--after-dir", str(b)]), 3)


if __name__ == "__main__":
    unittest.main()
