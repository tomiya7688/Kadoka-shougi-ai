"""かたいやつの league 接続（usi_match の出力からの指標算出と昇格判定）の検査。

閾値は検査のための値であり、運用の値ではありません。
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

import katai_league as kl  # noqa: E402
import katai_profile as kp  # noqa: E402

THRESHOLDS = {"major_cp": 300, "catastrophic_cp": 1000}


# {
#   "責務": {"_write_run": "usi_match 形式の games.jsonl と analysis.jsonl を作る"},
#   "処理": ["a を先手にして局ごとに 4 手を作る", "a の手（1 手目と 3 手目）の評価とラベルを書く"],
#   "引数": {"folder": "出力先", "games": "(result, [a の手の上書き dict 2 件]) の list"},
#   "戻り値": "なし"
# }
def _write_run(folder: Path, games: list) -> None:
    folder.mkdir(parents=True, exist_ok=True)
    game_rows, analysis = [], []
    for number, (result, own) in enumerate(games, start=1):
        times = [{"ply": p, "color": "black" if p % 2 else "white", "elapsed_ms": p * 10} for p in range(1, 5)]
        game_rows.append(
            {"game": number, "a_is_black": True, "result": result, "plies": 4, "opening_moves": [], "move_times": times}
        )
        for ply, override in zip((1, 3), own):
            row = {"game": number, "ply": ply, "eval_before_cp": 0, "eval_after_cp": 0,
                   "material_loss": 0, "king_safety_drop_cp": 0, "over_defense": False}
            row.update(override)
            analysis.append(row)
    for name, rows in (("games.jsonl", game_rows), ("analysis.jsonl", analysis)):
        (folder / name).write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")


# {
#   "責務": {"_profile": "検査用の Profile を作る"},
#   "戻り値": "Profile の dict",
#   "補足": ["閾値は検査用の値"]
# }
def _profile() -> dict:
    return {
        "format": kp.PROFILE_FORMAT,
        "version": 1,
        "profile_id": "t",
        "benchmark_set_id": "b",
        "thresholds": THRESHOLDS,
        "min_games": 2,
        "safety_rules": [
            {"metric": m, "max_worsening": 0.0} for m in ("loss_rate", "major_blunder_rate", "catastrophic_rate")
        ],
        "ceilings": {"over_defense_rate": 0.5, "draw_rate": 0.5},
        "improvement": {"min_gains": {"loss_rate": 0.1, "survival_length": 1.0}},
    }


# {
#   "責務": {"KataiLeagueTest": "指標算出・層別判定・CLI の振る舞いを確かめる"},
#   "処理": ["手で計算できる小さな対局で指標を確かめる", "入力の不備を拒否する", "CLI の終了コードを確かめる"]
# }
class KataiLeagueTest(unittest.TestCase):
    # {"責務": {"setUp": "一時フォルダを作る"}}
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)

    # {"責務": {"tearDown": "一時フォルダを削除する"}}
    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_metrics_from_known_games(self) -> None:
        crash = {"eval_before_cp": -400, "eval_after_cp": -2000, "material_loss": 8,
                 "king_safety_drop_cp": 500, "predicted_badness": 0.1, "forced_loss": True}
        safe = {"predicted_badness": 0.0, "forced_loss": False}
        winning = {**safe, "eval_before_cp": 1500, "eval_after_cp": 1500}
        _write_run(self.root / "r", [("b_win", [safe, crash]), ("a_win", [winning, safe])])
        m = kl.match_metrics(self.root / "r", THRESHOLDS, 5, 300)
        self.assertEqual(m["loss_rate"], 0.5)
        self.assertEqual(m["catastrophic_rate"], 0.5)
        self.assertEqual(m["catastrophic_false_negative_rate"], 1.0)
        self.assertEqual(m["eval_collapse_rate"], 0.5)
        self.assertEqual(m["king_safety_collapse_rate"], 0.5)
        self.assertEqual(m["disadvantage_collapse_rate"], 1.0)
        self.assertEqual(m["material_blunder_rate"], 0.25)
        self.assertEqual(m["forced_loss_entry_rate"], 0.5)
        self.assertEqual(m["over_defense_rate"], 0.0)
        self.assertEqual(m["safe_conversion_rate"], 1.0)
        self.assertEqual(m["eval_lower_quantile_cp"], -2000)
        self.assertEqual(m["inference_ms_mean"], 20.0)
        self.assertAlmostEqual(m["elo"], 0.0)

    def test_partial_label_and_missing_move_are_rejected(self) -> None:
        _write_run(self.root / "p", [("draw", [{"forced_loss": False}, {}])])
        with self.assertRaises(ValueError):
            kl.match_metrics(self.root / "p", THRESHOLDS, 5, 300)
        _write_run(self.root / "m", [("draw", [{}])])
        with self.assertRaises(ValueError):
            kl.match_metrics(self.root / "m", THRESHOLDS, 5, 300)

    def test_every_stratum_must_be_safe(self) -> None:
        _write_run(self.root / "lose", [("b_win", [{}, {}]), ("a_win", [{}, {}])])
        _write_run(self.root / "win", [("a_win", [{}, {}]), ("a_win", [{}, {}])])
        lose = kl.match_metrics(self.root / "lose", THRESHOLDS, 5, 300)
        win = kl.match_metrics(self.root / "win", THRESHOLDS, 5, 300)
        profile = kp.load_profile(_profile())
        better = kl.judge_league({"x": lose, "y": win}, {"x": win, "y": win}, profile)
        self.assertEqual(better["decision"], "promote")
        mixed = kl.judge_league({"x": lose, "y": win}, {"x": win, "y": lose}, profile)
        self.assertEqual(mixed["decision"], "keep_champion")
        with self.assertRaises(ValueError):
            kl.judge_league({"x": lose}, {"y": win}, profile)

    def test_cli_exit_codes(self) -> None:
        _write_run(self.root / "old", [("b_win", [{}, {}]), ("a_win", [{}, {}])])
        _write_run(self.root / "new", [("a_win", [{}, {}]), ("a_win", [{}, {}])])
        positions = [{"id": c, "category": c, "sfen": "s"} for c in kp.BENCHMARK_CATEGORIES]
        bench = {"format": kp.BENCHMARK_FORMAT, "version": 1, "set_id": "b", "positions": positions}
        (self.root / "profile.json").write_text(json.dumps(_profile()), encoding="utf-8")
        (self.root / "bench.json").write_text(json.dumps(bench), encoding="utf-8")

        # {"責務": {"run": "公式と候補を入れ替えて CLI を実行する"}, "引数": {"old": "公式", "new": "候補"}, "戻り値": "(終了コード, 出力)"}
        def run(old: str, new: str) -> tuple[int, str]:
            out = io.StringIO()
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
                code = kl.main([
                    "--profile", str(self.root / "profile.json"), "--benchmark", str(self.root / "bench.json"),
                    "--champion", f"x={self.root / old}", "--candidate", f"x={self.root / new}",
                    "--material-loss-threshold", "5", "--king-safety-drop-threshold-cp", "300",
                ])
            return code, out.getvalue()

        code, text = run("old", "new")
        self.assertEqual(code, 0)
        self.assertIn("総合判定: promote", text)
        self.assertEqual(run("new", "old")[0], 1)
        self.assertEqual(run("old", "absent")[0], 2)


if __name__ == "__main__":
    unittest.main()
