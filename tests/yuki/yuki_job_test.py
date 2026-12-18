"""yuki_job.py（GUI 向けのジョブ開始・進捗・停止・結果）を確かめる unittest。"""

from __future__ import annotations

import json
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_job  # noqa: E402


def wait_for(job_dir: Path, states: set[str]) -> dict:
    for _ in range(100):
        current = yuki_job.status(job_dir)
        if current["state"] in states:
            return current
        time.sleep(0.1)
    raise AssertionError(f"状態が {states} になりません: {current}")


class JobTest(unittest.TestCase):
    def test_none_before_start(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(yuki_job.status(Path(tmp))["state"], "none")

    def test_completed_and_failed(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            job = Path(tmp) / "ok"
            yuki_job.start_job(job, [sys.executable, "-c", "print('done')"])
            self.assertEqual(wait_for(job, {"completed", "failed"})["state"], "completed")
            bad = Path(tmp) / "bad"
            yuki_job.start_job(bad, [sys.executable, "-c", "import sys; sys.exit(3)"])
            done = wait_for(bad, {"completed", "failed"})
            self.assertEqual((done["state"], done["exit_code"]), ("failed", 3))

    def test_stop_running_job(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            job = Path(tmp) / "long"
            yuki_job.start_job(job, [sys.executable, "-c", "import time; time.sleep(60)"])
            self.assertEqual(yuki_job.status(job)["state"], "running")
            with self.assertRaises(yuki_job.JobError):
                yuki_job.start_job(job, [sys.executable, "-c", "pass"])
            self.assertTrue(yuki_job.stop_job(job))
            self.assertEqual(wait_for(job, {"stopped", "failed", "completed"})["state"], "stopped")
            self.assertFalse(yuki_job.stop_job(job))

    def test_result_reads_log(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            job = Path(tmp)
            (job / "loop_log.json").write_text(json.dumps([{"round": 1}]), encoding="utf-8")
            (job / "current_weights.txt").write_text("w.json", encoding="utf-8")
            result = yuki_job.job_result(job)
            self.assertEqual(result["rounds"], [{"round": 1}])
            self.assertEqual(result["current_weights"], "w.json")

    def test_trigger_every_n_games(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            games = Path(tmp) / "league"
            games.mkdir()
            job = Path(tmp) / "job"
            command = [sys.executable, "-c", "pass"]
            (games / "a.jsonl").write_text('{"g":1}\n{"g":2}\n', encoding="utf-8")
            self.assertIsNone(yuki_job.maybe_trigger(job, games, 3, command))
            (games / "b.jsonl").write_text('{"g":3}\n', encoding="utf-8")
            self.assertIsNotNone(yuki_job.maybe_trigger(job, games, 3, command))
            wait_for(job, {"completed", "failed"})
            self.assertIsNone(yuki_job.maybe_trigger(job, games, 3, command))
            with self.assertRaises(yuki_job.JobError):
                yuki_job.maybe_trigger(job, games, 0, command)

    def test_loop_progress_and_stop(self) -> None:
        import yuki_loop

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            yuki_loop.write_progress(root, "running", 2, 5, "train")
            self.assertEqual(yuki_job.read_json(root / "progress.json"), {"state": "running", "round": 2, "rounds": 5, "stage": "train"})
            self.assertFalse(yuki_loop.stop_requested(root))
            (root / "STOP").write_text("x", encoding="utf-8")
            self.assertTrue(yuki_loop.stop_requested(root))


if __name__ == "__main__":
    unittest.main()
