"""compare_cycle.py の自動比較（対局・判定・記録・採用中の更新）を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

FAKE_ENGINE = REPO_ROOT / "tests" / "usi_match" / "fake_usi_engine.py"
# 偽の対局ランナー。EvalDir の名前の末尾の数字を a の勝ち数にする（4局）。名前が fail なら失敗する。
FAKE_MATCH = """
import json, sys
from pathlib import Path
args = dict(zip(sys.argv[1::2], sys.argv[2::2]))
eval_dir = json.loads(Path(args["--config"]).read_text())["engines"]["a"]["options"]["EvalDir"]
if eval_dir == "fail":
    sys.exit(1)
wins = int(eval_dir[-1])
out = Path(args["--out"])
out.mkdir(parents=True)
games = [{"game": i, "result": "a_win" if i < wins else "b_win", "reason": "resign", "plies": 10} for i in range(4)]
(out / "games.jsonl").write_text("".join(json.dumps(g) + "\\n" for g in games))
(out / "summary.json").write_text(json.dumps({"games": 4, "a_win": wins}))
"""


@unittest.skipUnless(
    shutil.which("taskset") and shutil.which("nice"),
    "Linux 以外では学習の枠（flock と taskset）が使えないため skip（Issue #428）",
)
class CompareCycleTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時フォルダに、基の設定・manifest・偽の対局ランナーを用意する"},
    #   "処理": ["入力ファイルを書く", "枠のロックを一時フォルダに向ける"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに書く", "環境変数": "枠のロックの場所を変える"}
    # }
    def setUp(self) -> None:
        import compare_cycle

        self.module = compare_cycle
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        previous = os.environ.get("KADOKA_LEARN_LOCK")
        os.environ["KADOKA_LEARN_LOCK"] = str(self.root / "slot.lock")
        self.addCleanup(
            lambda: os.environ.pop("KADOKA_LEARN_LOCK")
            if previous is None
            else os.environ.__setitem__("KADOKA_LEARN_LOCK", previous)
        )
        engine = {"name": "a", "command": sys.executable, "args": [str(FAKE_ENGINE), "--mode", "resign"], "options": {"EvalDir": "x"}}
        base = {
            "engines": {"a": engine, "b": dict(engine, name="b", options={})},
            "match": {"games": 4, "go": {"nodes": 1}, "opening_plies": 0},
        }
        (self.root / "base.json").write_text(json.dumps(base), encoding="utf-8")
        (self.root / "manifest.json").write_text(json.dumps({"dataset_id": "ds1", "games_file_sha256": "ab"}), encoding="utf-8")
        (self.root / "fake_match.py").write_text(FAKE_MATCH, encoding="utf-8")
        self.adopted = self.root / "adopted.json"

    # {
    #   "責務": {"run_cli": "自動比較を1回実行し、終了コードを返す"},
    #   "処理": ["引数を組み立てて main を呼ぶ", "出力は捕まえる"],
    #   "引数": {"name": "出力先の名前", "before": "学習前の評価先", "after": "学習後の評価先", "runner": "対局ランナー。None なら偽のランナー"},
    #   "戻り値": {"code": "終了コード"},
    #   "副作用": {"ファイル": "一時フォルダに結果を書く"}
    # }
    def run_cli(self, name: str, before: str, after: str, runner: str | None = None) -> int:
        argv = [
            "--base", str(self.root / "base.json"),
            "--before-eval-dir", before, "--after-eval-dir", after,
            "--checkpoint-before", "ck-" + before, "--checkpoint-after", "ck-" + after,
            "--dataset-manifest", str(self.root / "manifest.json"),
            "--adopted", str(self.adopted), "--out-dir", str(self.root / name),
            "--metric", "win_rate", "--min-gain", "0", "--min-games", "4",
            "--usi-match", runner or str(self.root / "fake_match.py"),
        ]
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return self.module.main(argv)

    # {
    #   "責務": {"test_adopt_then_reject_keeps_adopted": "改善は採用して採用中を更新し、悪化は採用中を変えないことを確かめる"},
    #   "処理": ["改善する比較で採用中が更新されることを調べる", "悪化する比較で採用中が変わらず記録は残ることを調べる", "採用中と違う学習前の指定と、対局の失敗を調べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに書く"}
    # }
    def test_adopt_then_reject_keeps_adopted(self) -> None:
        self.assertEqual(self.run_cli("c1", "eval1", "eval3"), 0)
        adopted = self.adopted.read_text(encoding="utf-8")
        self.assertEqual(json.loads(adopted)["checkpoint_id"], "ck-eval3")

        self.assertEqual(self.run_cli("c2", "eval3", "eval2"), 1)
        self.assertEqual(self.adopted.read_text(encoding="utf-8"), adopted)
        record = json.loads((self.root / "c2" / "record.json").read_text(encoding="utf-8"))
        self.assertEqual(record["judgement"]["decision"], "reject")
        self.assertEqual(record["dataset"]["dataset_id"], "ds1")
        self.assertEqual((record["checkpoint_before"], record["checkpoint_id"]), ("ck-eval3", "ck-eval2"))

        self.assertEqual(self.run_cli("c3", "eval1", "eval4"), 2)
        self.assertFalse((self.root / "c3").exists())
        self.assertEqual(self.run_cli("c4", "eval3", "fail"), 3)
        self.assertEqual(self.adopted.read_text(encoding="utf-8"), adopted)

    # {
    #   "責務": {"test_real_runner_without_gain": "実際の usi_match を偽の USI エンジンで動かし、改善が無ければ採用しないことを確かめる"},
    #   "処理": ["同じ強さの前後を比較する", "reject になり採用中ファイルが作られないことを調べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"プロセス": "usi_match と偽エンジンを起動する"}
    # }
    def test_real_runner_without_gain(self) -> None:
        runner = str(REPO_ROOT / "tools" / "usi_match" / "usi_match.py")
        self.assertEqual(self.run_cli("real", "before", "after", runner), 1)
        self.assertFalse(self.adopted.exists())


if __name__ == "__main__":
    unittest.main()
