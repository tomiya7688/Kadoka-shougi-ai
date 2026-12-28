"""かたいやつ league evaluation 接続の検査（標準ライブラリの unittest のみ）。

閾値は検査のための値で、運用値ではありません（#201）。
"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "katai_profile"))

import katai_profile as kp  # noqa: E402
import league_eval as le  # noqa: E402


# {
#   "責務": "1 手分の検査用ラベルを作る",
#   "処理": ["全ての真偽値を False にし、指定値で上書きする"],
#   "引数": {"eval_cp": "手の前の評価値", "drop": "悪化量", "flags": "上書きする項目"},
#   "戻り値": "手ラベルの dict"
# }
def move(eval_cp: int = 0, drop: int = 0, **flags: object) -> dict:
    return {"eval_cp": eval_cp, "eval_drop_cp": drop, **{k: False for k in le.BOOL_LABELS}, **flags}


# {
#   "責務": "usi_match 形式の対局フォルダとラベルを書き、CLI の指定文字列を返す",
#   "処理": ["先手の a が 1 手指す 2 手の局を作る", "games.jsonl・summary.json・labels.json を書く"],
#   "引数": {"root": "出力先", "results": "局ごとの結果", "drop": "a の手の悪化量"},
#   "戻り値": "層=フォルダ=ラベル の文字列"
# }
def write_side(root: Path, results: list[str], drop: int = 0) -> str:
    root.mkdir()
    rows = [
        {"game": i, "opening_moves": [], "a_is_black": True, "result": r, "reason": "resign",
         "plies": 2, "moves": ["7g7f", "3c3d"]}
        for i, r in enumerate(results)
    ]
    (root / "games.jsonl").write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
    summary = {"games": len(rows), "a_win": results.count("a_win")}
    (root / "summary.json").write_text(json.dumps(summary), encoding="utf-8")
    labels = {"format": le.LABELS_FORMAT, "version": 1, "evaluator_id": "eval-test",
              "games": [{"game": i, "moves": [move(500, drop)]} for i in range(len(rows))]}
    (root / "labels.json").write_text(json.dumps(labels), encoding="utf-8")
    return f"pool={root}={root / 'labels.json'}"


# {
#   "責務": {"LeagueEvalTest": "指標・rating・対の区間・CLI の接続を確かめる"},
#   "処理": ["既知の入力の指標を確かめる", "不整合を拒否する", "CLI の終了コードを確かめる"]
# }
class LeagueEvalTest(unittest.TestCase):
    # {
    #   "責務": {"_profile": "敗率の悪化を許さない検査用 Profile を作る"},
    #   "処理": ["安全勝ち切り率の改善を昇格の根拠にする"],
    #   "戻り値": "Profile の dict"
    # }
    def _profile(self) -> dict:
        return {
            "format": kp.PROFILE_FORMAT, "version": 1, "profile_id": "t", "benchmark_set_id": "b",
            "thresholds": {"major_cp": 300, "catastrophic_cp": 1000}, "min_games": 2,
            "safety_rules": [{"metric": m, "max_worsening": 0.0}
                             for m in ("loss_rate", "major_blunder_rate", "catastrophic_rate")],
            "ceilings": {"over_defense_rate": 0.5, "draw_rate": 0.5},
            "improvement": {"min_gains": {"win_conversion_rate": 0.1, "survival_length": 1}},
        }

    def test_metrics_from_labels(self) -> None:
        records = [
            {"result": "win", "plies": 40, "moves": [move(600)], "peak_memory_mb": 10, "key": 1},
            {"result": "loss", "plies": 30, "peak_memory_mb": None, "key": 2, "moves": [
                move(-600, 1200, king_safety_collapse=True), move(-900, 1500, predicted_catastrophic=True)]},
        ]
        m = le.league_metrics(records, self._profile(), 500)
        self.assertEqual(m["loss_rate"], 0.5)
        self.assertEqual(m["win_conversion_rate"], 1.0)
        self.assertEqual(m["disadvantaged_collapse_rate"], 1.0)
        self.assertEqual(m["catastrophic_false_negative_rate"], 0.5)
        self.assertEqual(m["king_safety_collapse_rate"], 0.5)
        self.assertEqual(m["survival_p10"], 30)
        self.assertEqual(m["peak_memory_mb"], 10)
        self.assertIsNone(m["think_ms_mean"])

    def test_latest_rating_and_pairs(self) -> None:
        text = ("kadoka.rating_store.v1\nP\ta\nP\tb\n"
                "G\t1\ta\tb\tblack_win\t1600\t290\t1400\t290\nG\t2\tb\ta\tdraw\t1410\t280\t1590\t280\n")
        self.assertEqual(le.latest_rating(text, "a"), 1590.0)
        self.assertEqual(le.latest_rating(text, "b"), 1410.0)
        with self.assertRaises(ValueError):
            le.latest_rating(text, "c")
        champion = [{"key": 1, "result": "loss"}, {"key": 2, "result": "loss"}]
        candidate = [{"key": 1, "result": "win"}, {"key": 2, "result": "win"}, {"key": 3, "result": "win"}]
        ci = le.paired_loss_difference(champion, candidate)
        self.assertEqual((ci["pairs"], ci["mean"], ci["low"]), (2, -1.0, -1.0))

    def test_label_count_must_match_moves(self) -> None:
        rows = [{"game": 0, "moves": ["a", "b", "c"], "opening_moves": [], "a_is_black": True, "result": "draw"}]
        with self.assertRaises(ValueError):
            le.join_games(rows, {0: {"moves": [move()]}}, "pool")

    def test_cli_decisions(self) -> None:
        cases = (
            (["b_win", "a_win"], ["a_win", "a_win"], 0, 0),
            (["a_win", "a_win"], ["b_win", "a_win"], 0, 1),
            (["b_win", "a_win"], ["a_win", "a_win"], 2000, 1),
        )
        for champion, candidate, drop, code in cases:
            with self.subTest(code=code, drop=drop), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                (root / "p.json").write_text(json.dumps(self._profile()), encoding="utf-8")
                bench = {"format": kp.BENCHMARK_FORMAT, "version": 1, "set_id": "b", "positions": [
                    {"id": c, "category": c, "sfen": "test"} for c in kp.BENCHMARK_CATEGORIES]}
                (root / "b.json").write_text(json.dumps(bench), encoding="utf-8")
                argv = ["--profile", str(root / "p.json"), "--benchmark", str(root / "b.json"),
                        "--win-chance-cp", "500",
                        "--champion", write_side(root / "champ", champion),
                        "--candidate", write_side(root / "cand", candidate, drop)]
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    self.assertEqual(le.main(argv), code)
                self.assertIn("相手層別の安全判定", out.getvalue())


if __name__ == "__main__":
    unittest.main()
