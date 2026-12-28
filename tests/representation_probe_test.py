"""表現診断（linear probe）v1 の検査（合成データ、標準ライブラリの unittest のみ）。"""

from __future__ import annotations

import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "representation_probe"))
sys.dont_write_bytecode = True

import representation_probe as rp  # noqa: E402


# {
#   "責務": {"make_lines": "概念の有無が分かっている合成の表現dumpを作る"},
#   "処理": ["乱数の潜在値を3つ作る", "mobilityは表現に線形に含め、holesは含めない", "collapse指定なら全次元を1つの潜在値の倍数にする"],
#   "引数": {"generation": "世代名", "collapse": "表現を1方向に潰すか", "kind": "表現の種別"},
#   "戻り値": "JSON Lines の行の list"
# }
def make_lines(generation: str = "g1", collapse: bool = False, kind: str = "raw") -> list[str]:
    rng = random.Random(7)
    header = {
        "schema": rp.DUMP_SCHEMA,
        "model_id": "synthetic",
        "generation": generation,
        "representation_kind": kind,
        "layer": "hidden",
    }
    lines = [json.dumps(header)]
    for index in range(80):
        mobility, other, holes = (rng.gauss(0, 1) for _ in range(3))
        vector = [other, 2 * other, -other, 0.0] if collapse else [mobility + other, mobility - other, other, 0.0]
        row = {
            "position_id": f"p{index:03d}",
            "split": "train" if index < 60 else "test",
            "representation": vector,
            "concepts": {"mobility": mobility, "holes": holes},
        }
        lines.append(json.dumps(row))
    return lines


# {
#   "責務": {"RepresentationProbeTest": "復元の可否、退化指標、世代比較、不正入力を確かめる"},
#   "補足": ["合成データの結果であり、実モデルの性質は示さない"]
# }
class RepresentationProbeTest(unittest.TestCase):
    # {
    #   "責務": {"test_recovers_encoded_concept_only": "表現に含む概念だけが復元できることを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_recovers_encoded_concept_only(self) -> None:
        report = rp.run_probe(rp.parse_dump(make_lines()))
        self.assertGreater(report["concepts"]["mobility"]["r2"], 0.95)
        self.assertGreater(report["concepts"]["mobility"]["selectivity"], 0.5)
        self.assertLess(report["concepts"]["holes"]["r2"], 0.2)
        self.assertEqual(report["collapse"]["dead_dimensions"], 1)
        self.assertEqual(report["use"], "diagnostic_only")

    # {
    #   "責務": {"test_compare_generations": "世代比較で低下した概念とcollapseが出ることを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_compare_generations(self) -> None:
        base = rp.run_probe(rp.parse_dump(make_lines("g1")))
        target = rp.run_probe(rp.parse_dump(make_lines("g2", collapse=True)))
        diff = rp.compare_reports(base, target)
        self.assertEqual(diff["negative_transfer_candidates"], ["mobility"])
        self.assertLess(diff["effective_rank_delta"], -0.5)
        self.assertAlmostEqual(target["collapse"]["effective_rank"], 1.0)

    # {
    #   "責務": {"test_compare_rejects_different_conditions": "条件の違う報告を比較しないことを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_compare_rejects_different_conditions(self) -> None:
        base = rp.run_probe(rp.parse_dump(make_lines()))
        for other in (
            rp.run_probe(rp.parse_dump(make_lines(kind="integrated"))),
            rp.run_probe(rp.parse_dump(make_lines()), ridge=2.0),
            rp.run_probe(rp.parse_dump(make_lines()[:-1])),
        ):
            with self.assertRaises(ValueError):
                rp.compare_reports(base, other)

    # {
    #   "責務": {"test_invalid_input": "漏洩や形式不正を拒否することを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_invalid_input(self) -> None:
        lines = make_lines()
        short = json.loads(lines[1])
        short["position_id"] = "short"
        short["representation"] = [1.0]
        for broken in (
            lines + [lines[1]],
            lines + [json.dumps(short)],
            lines[:61],
            [lines[0].replace('"raw"', '"full"')] + lines[1:],
            lines + [lines[1].replace("p000", "nan").replace("0.0]", "NaN]")],
        ):
            with self.assertRaises(ValueError):
                rp.parse_dump(broken)
        with self.assertRaises(ValueError):
            rp.run_probe(rp.parse_dump(lines), ridge=0.0)

    # {
    #   "責務": {"test_constant_concept": "定数の概念は R2 を出さないことを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_constant_concept(self) -> None:
        lines = make_lines()
        rows = [json.loads(line) for line in lines[1:]]
        for row in rows:
            row["concepts"]["holes"] = 3.0
        report = rp.run_probe(rp.parse_dump(lines[:1] + [json.dumps(row) for row in rows]))
        self.assertIsNone(report["concepts"]["holes"]["r2"])

    # {
    #   "責務": {"test_cli_round_trip": "CLI の run と compare が決定的に動くことを確かめる"},
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_cli_round_trip(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "dump.jsonl").write_text("\n".join(make_lines()), encoding="utf-8")
            for name in ("a.json", "b.json"):
                self.assertEqual(rp.main(["run", "--input", str(root / "dump.jsonl"), "--output", str(root / name)]), 0)
            self.assertEqual((root / "a.json").read_bytes(), (root / "b.json").read_bytes())
            args = ["compare", "--base", str(root / "a.json"), "--target", str(root / "b.json")]
            self.assertEqual(rp.main(args + ["--output", str(root / "diff.json")]), 0)
            missing = ["run", "--input", str(root / "none"), "--output", str(root / "c.json")]
            self.assertEqual(rp.main(missing), 1)


if __name__ == "__main__":
    unittest.main()
