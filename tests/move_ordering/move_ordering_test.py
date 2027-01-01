"""move_ordering.py の学習・評価・入力検査・CLI を検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

# tools/move_ordering を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "move_ordering"))

import move_ordering  # noqa: E402


# {
#   "責務": {"make_raw_node": "検査用の JSON ノードの辞書を作る"},
#   "処理": ["手の名前・特徴・PV の印を並べる", "cutoff_move を指定の値にする"],
#   "引数": {"node_id": "ノードの識別子", "moves": "手の辞書の一覧", "cutoff_move": "cutoff の手（なければ None）", "depth": "残り深さ"},
#   "戻り値": {"raw": "JSON にできる辞書"}
# }
def make_raw_node(node_id: str, moves: list, cutoff_move: object, depth: int = 3) -> dict:
    return {"node_id": node_id, "depth": depth, "moves": moves, "cutoff_move": cutoff_move}


# {
#   "責務": {"synthetic_nodes": "history 特徴の最も高い手が cutoff を起こす、決まった規則の探索トレースを作る"},
#   "処理": ["seed つきの乱数で各ノードの手と history 特徴を作る", "基準の順序は乱数で並べた順にする", "history が最大の手を cutoff にする"],
#   "引数": {"count": "ノード数", "moves_per_node": "1ノードの合法手の数", "seed": "乱数種"},
#   "戻り値": {"nodes": "parse_node で読める Node の一覧"}
# }
def synthetic_nodes(count: int, moves_per_node: int, seed: int) -> list:
    rng = random.Random(seed)
    nodes = []
    for node_index in range(count):
        raw_moves = []
        for move_index in range(moves_per_node):
            raw_moves.append(
                {
                    "move": f"m{move_index}",
                    "features": {"history": rng.random(), "is_capture": float(rng.random() < 0.2)},
                    "in_pv": move_index == 0,
                }
            )
        rng.shuffle(raw_moves)
        best = max(raw_moves, key=lambda item: item["features"]["history"])
        nodes.append(move_ordering.parse_node(make_raw_node(f"n{node_index}", raw_moves, best["move"]), f"n{node_index}"))
    return nodes


# {
#   "責務": {"run_cli": "CLI を引数で実行し、終了コードと標準エラーを返す"},
#   "処理": ["main を呼び、標準出力と標準エラーを捕まえる"],
#   "引数": {"argv": "main に渡す引数の配列"},
#   "戻り値": {"code": "終了コード", "out": "標準出力", "err": "標準エラー"},
#   "副作用": {}
# }
def run_cli(argv: list) -> tuple:
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = move_ordering.main(argv)
    return code, out.getvalue(), err.getvalue()


class ParseNodeTest(unittest.TestCase):
    # {
    #   "責務": {"test_valid_node_is_read": "正しいノードが Node になり、手の順序が保たれることを確かめる"},
    #   "処理": ["正しい辞書を parse_node に渡す", "手の名前の順と cutoff_move を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_valid_node_is_read(self) -> None:
        raw = make_raw_node(
            "a",
            [
                {"move": "x", "features": {"history": 1}, "in_pv": False},
                {"move": "y", "features": {"history": 2}, "in_pv": True},
            ],
            "y",
        )
        node = move_ordering.parse_node(raw, "test")
        self.assertEqual([m.move for m in node.moves], ["x", "y"])
        self.assertEqual(node.cutoff_move, "y")

    # {
    #   "責務": {"test_invalid_nodes_are_rejected": "不正なノードが OrderingError になることを確かめる"},
    #   "処理": ["bool の特徴、NaN、手の重複、cutoff が手にない場合、depth が 0 の場合を順に渡す"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_invalid_nodes_are_rejected(self) -> None:
        ok_move = {"move": "x", "features": {"history": 1}, "in_pv": False}
        cases = [
            make_raw_node("a", [{"move": "x", "features": {"history": True}, "in_pv": False}], None),
            make_raw_node("a", [{"move": "x", "features": {"history": float("nan")}, "in_pv": False}], None),
            make_raw_node("a", [ok_move, dict(ok_move)], None),
            make_raw_node("a", [ok_move], "zz"),
            make_raw_node("a", [ok_move], None, depth=0),
        ]
        for raw in cases:
            with self.subTest(raw=raw):
                with self.assertRaises(move_ordering.OrderingError):
                    move_ordering.parse_node(raw, "test")


class ExamplesAndTrainTest(unittest.TestCase):
    # {
    #   "責務": {"test_cutoff_examples_skip_nodes_without_cutoff": "cutoff が無いノードは cutoff の例にならず、cutoff の手だけ 1 になることを確かめる"},
    #   "処理": ["cutoff ありとなしのノードを作る", "examples_for の件数と教師を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_cutoff_examples_skip_nodes_without_cutoff(self) -> None:
        with_cut = move_ordering.parse_node(
            make_raw_node(
                "a",
                [
                    {"move": "x", "features": {"history": 1}, "in_pv": False},
                    {"move": "y", "features": {"history": 2}, "in_pv": False},
                ],
                "y",
            ),
            "a",
        )
        without = move_ordering.parse_node(
            make_raw_node("b", [{"move": "x", "features": {"history": 1}, "in_pv": False}], None),
            "b",
        )
        self.assertEqual(move_ordering.examples_for(without, "cutoff"), [])
        labels = [label for _, label in move_ordering.examples_for(with_cut, "cutoff")]
        self.assertEqual(labels, [0, 1])

    # {
    #   "責務": {"test_train_learns_cutoff_earlier_than_baseline": "学習後の順序で cutoff の順位が基準より早くなることを確かめる"},
    #   "処理": ["学習用と評価用のトレースを作る", "学習させる", "評価の平均順位が基準より小さいことを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_train_learns_cutoff_earlier_than_baseline(self) -> None:
        nodes = synthetic_nodes(count=120, moves_per_node=12, seed=7)
        train_nodes, test_nodes = move_ordering.split_nodes(nodes, 4)
        orderer = move_ordering.train(
            train_nodes, "cutoff", epochs=5, learning_rate=0.5, l2=0.0, seed=1
        )
        report = move_ordering.evaluate(test_nodes, orderer)
        self.assertLess(report["learned_mean_rank"], report["baseline_mean_rank"])
        self.assertGreater(report["learned_top1_rate"], report["baseline_top1_rate"])

    # {
    #   "責務": {"test_train_requires_both_labels": "正例か負例だけの target は学習できないことを確かめる"},
    #   "処理": ["cutoff が無いトレースで cutoff の学習を試す", "OrderingError を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_train_requires_both_labels(self) -> None:
        node = move_ordering.parse_node(
            make_raw_node("a", [{"move": "x", "features": {"history": 1}, "in_pv": True}], None),
            "a",
        )
        with self.assertRaises(move_ordering.OrderingError):
            move_ordering.train([node], "cutoff", epochs=1, learning_rate=0.1, l2=0.0, seed=0)

    # {
    #   "責務": {"test_order_is_stable_on_ties": "同点の手は基準の順序のまま並ぶことを確かめる"},
    #   "処理": ["重みも切片も無い学習器で並べ替える", "基準の順序と同じになることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_order_is_stable_on_ties(self) -> None:
        moves = [
            move_ordering.Move(move=name, features={}, in_pv=False) for name in ("a", "b", "c")
        ]
        orderer = move_ordering.LinearOrderer(target="cutoff")
        self.assertEqual(orderer.order(moves), [0, 1, 2])


class HistoryAndSerializationTest(unittest.TestCase):
    # {
    #   "責務": {"test_history_accumulates_depth_squared": "cutoff の結果から depth の2乗が積み上がることを確かめる"},
    #   "処理": ["2つのノードの cutoff を記録する", "得点と未記録の手の得点を確かめる", "depth 0 は拒否されることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_history_accumulates_depth_squared(self) -> None:
        table = move_ordering.HistoryTable()
        table.record_cutoff("x", 2)
        table.record_cutoff("x", 3)
        self.assertEqual(table.score("x"), 13.0)
        self.assertEqual(table.score("unseen"), 0.0)
        with self.assertRaises(move_ordering.OrderingError):
            table.record_cutoff("x", 0)

    # {
    #   "責務": {"test_model_round_trip": "保存した学習器を読み戻すと同じ順序になることを確かめる"},
    #   "処理": ["学習器を作って辞書にし、戻す", "同じ手の並びで順序が一致することを確かめる", "種類が違う辞書は拒否されることを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_model_round_trip(self) -> None:
        orderer = move_ordering.LinearOrderer(target="pv_in", weights={"history": 0.5}, bias=-0.25)
        restored = move_ordering.LinearOrderer.from_dict(json.loads(json.dumps(orderer.to_dict())))
        moves = [
            move_ordering.Move(move="a", features={"history": 1.0}, in_pv=False),
            move_ordering.Move(move="b", features={"history": 3.0}, in_pv=False),
        ]
        self.assertEqual(restored.order(moves), orderer.order(moves))
        with self.assertRaises(move_ordering.OrderingError):
            move_ordering.LinearOrderer.from_dict({"kind": "other", "target": "cutoff"})

    # {
    #   "責務": {"test_split_is_deterministic": "評価用の分け方が毎回同じで、2未満の間隔は拒否されることを確かめる"},
    #   "処理": ["10ノードを 5 つおきに分ける", "評価用の個数を確かめる", "間隔 1 は拒否する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_split_is_deterministic(self) -> None:
        nodes = synthetic_nodes(count=10, moves_per_node=2, seed=3)
        train_nodes, test_nodes = move_ordering.split_nodes(nodes, 5)
        self.assertEqual(len(test_nodes), 2)
        self.assertEqual(len(train_nodes), 8)
        with self.assertRaises(move_ordering.OrderingError):
            move_ordering.split_nodes(nodes, 1)


class CliTest(unittest.TestCase):
    # {
    #   "責務": {"test_cli_train_writes_summary": "CLI が学習結果を書き、終了コード 0 を返すことを確かめる"},
    #   "処理": ["一時フォルダにトレースを書く", "train を実行する", "出力の評価と終了コードを確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_cli_train_writes_summary(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            trace = Path(tmp) / "trace.jsonl"
            lines = []
            for node_index in range(60):
                raw_moves = [
                    {"move": f"m{i}", "features": {"history": float((node_index + i) % 5)}, "in_pv": i == 0}
                    for i in range(6)
                ]
                best = max(raw_moves, key=lambda item: item["features"]["history"])
                lines.append(json.dumps(make_raw_node(f"n{node_index}", raw_moves, best["move"])))
            trace.write_text("\n".join(lines) + "\n", encoding="utf-8")
            out = Path(tmp) / "result.json"
            code, _, err = run_cli(
                [
                    "--trace", str(trace), "--target", "cutoff", "--out", str(out),
                    "--epochs", "3", "--learning-rate", "0.3", "--l2", "0.0",
                    "--seed", "1", "--test-every", "4",
                ]
            )
            self.assertEqual(code, move_ordering.EXIT_OK, err)
            summary = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual(summary["train_nodes"] + summary["test_nodes"], 60)
            self.assertIn("baseline_mean_rank", summary["evaluation"])

    # {
    #   "責務": {"test_cli_rejects_bad_trace": "形式の不正なトレースで終了コード 2 を返すことを確かめる"},
    #   "処理": ["JSON でない行を含むトレースを書く", "train を実行する", "終了コード 2 を確かめる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_cli_rejects_bad_trace(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            trace = Path(tmp) / "bad.jsonl"
            trace.write_text("not json\n", encoding="utf-8")
            code, _, err = run_cli(
                [
                    "--trace", str(trace), "--target", "cutoff", "--out", str(Path(tmp) / "r.json"),
                    "--epochs", "1", "--learning-rate", "0.1", "--l2", "0.0",
                    "--seed", "0", "--test-every", "2",
                ]
            )
            self.assertEqual(code, move_ordering.EXIT_INPUT_ERROR)
            self.assertIn("1 行目", err)


if __name__ == "__main__":
    unittest.main()
