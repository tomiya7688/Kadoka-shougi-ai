"""AI Pool の usi_match 棋譜を、出所ごとに replay へ取り込む経路の検査。Issue #313。

引数1: kadoka_pool_ingest の実行ファイルのパス。
合成の games.jsonl（usi_match 形式）を2つの出所に分け、変換と取り込みと出所の区別を確かめる。
"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "expert_iteration"))

import pool_ingest_pipeline  # noqa: E402
from usi_records_to_tsv import convert  # noqa: E402

INGEST_BIN = ""
# 開始局面から合法な手順（先手の勝ちで終わる合成棋譜の手列の先頭部分）
LEGAL_MOVES = ["7g7f", "3c3d", "2g2f", "8c8d", "2f2e", "8d8e", "6i7h", "4a3b"]


# {
#   "責務": "usi_match 形式の棋譜1行を作る",
#   "引数": {"a_is_black": "a が先手か", "result": "結果", "moves": "手順"},
#   "戻り値": "JSON 1行の文字列"
# }
def record_line(a_is_black: bool, result: str, moves) -> str:
    return json.dumps({"a_is_black": a_is_black, "result": result, "moves": list(moves), "plies": len(moves)})


class PoolIngestPipelineTest(unittest.TestCase):
    # {
    #   "責務": "変換が先後と結果を TSV に正しく写すことを確かめる",
    #   "処理": ["1: a が先手の棋譜と後手の棋譜を変換する", "2: TSV の先頭の列を確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": "なし"
    # }
    def test_convert_maps_side_and_result(self):
        rows = list(convert([record_line(True, "a_win", LEGAL_MOVES), record_line(False, "b_win", LEGAL_MOVES)]))
        self.assertEqual(rows[0].split("\t")[0], "1")
        self.assertEqual(rows[1].split("\t")[0], "0")
        self.assertEqual(rows[0].split("\t")[1], "a_win")

    # {
    #   "責務": "2つの出所の棋譜を別々に取り込み、応答が出所ごとに分かれることを確かめる",
    #   "処理": ["1: 出所 alpha と beta の games.jsonl を作る", "2: ingest_sources で取り込む", "3: 応答に両出所の名前があり、要約が2行あることを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": "なし"
    # }
    def test_sources_are_ingested_separately(self):
        with tempfile.TemporaryDirectory() as tmp:
            alpha = Path(tmp) / "alpha.jsonl"
            beta = Path(tmp) / "beta.jsonl"
            alpha.write_text("\n".join([record_line(True, "a_win", LEGAL_MOVES)] * 2) + "\n", encoding="utf-8")
            beta.write_text("\n".join([record_line(False, "b_win", LEGAL_MOVES)] * 2) + "\n", encoding="utf-8")
            text, summaries = pool_ingest_pipeline.ingest_sources(
                [("alpha", alpha), ("beta", beta)],
                Path(INGEST_BIN), "a", "league-1", "own-1", 100, 1, 1000)
        # 応答の出所は pool:<相手ID>。出所ごとに分かれて入っていることを確かめる
        self.assertIn("pool:alpha", text)
        self.assertIn("pool:beta", text)
        self.assertNotIn("pool:gamma", text)
        self.assertEqual(len(summaries), 2)
        self.assertTrue(summaries[0].startswith("alpha: "))
        self.assertEqual(summaries[0].count("ai_pool:"), 1)
        self.assertIn("bad=0", summaries[0])
        self.assertIn("bad=0", summaries[1])

    # {
    #   "責務": "出所ごとの上限件数が効くことを確かめる",
    #   "処理": ["1: 上限1件で1出所の取り込みを行う", "2: 取り出し件数が上限以下であることを確かめる"],
    #   "引数": {"self": "テストケース"},
    #   "戻り値": "なし"
    # }
    def test_capacity_limits_each_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "src.jsonl"
            src.write_text("\n".join([record_line(True, "a_win", LEGAL_MOVES)] * 3) + "\n", encoding="utf-8")
            text, summaries = pool_ingest_pipeline.ingest_sources(
                [("gamma", src)], Path(INGEST_BIN), "a", "league-1", "own-1", 100, 1, 1)
        picked = [line for line in summaries[0].split() if line.startswith("picked=")]
        self.assertEqual(len(picked), 1)
        self.assertLessEqual(int(picked[0].split("=")[1]), 1)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: pool_ingest_pipeline_test.py <kadoka_pool_ingest>", file=sys.stderr)
        sys.exit(2)
    INGEST_BIN = sys.argv[1]
    sys.argv = sys.argv[:1]
    unittest.main(verbosity=2)
