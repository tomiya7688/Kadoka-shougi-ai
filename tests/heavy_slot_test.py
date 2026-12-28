#!/usr/bin/env python3
"""学習ジョブ実行器（tools/heavy_job/run_heavy_slot.sh）の CTest 試験。

成功・失敗・ロック競合の3件を、合成データ（python3 -c の数行）で検査する。
使い方: heavy_slot_test.py <run_heavy_slot.sh のパス>
"""

# {
#   "責務": "実行器の成功・失敗・ロック競合を合成データで検査する（モジュール全体）",
#   "処理": ["成功ケースで学習率の探索と result.json を検査する", "失敗ケースで終了コードと失敗の記録を検査する", "ロック保持中の起動が 75 で拒否されることを検査する"],
#   "引数": "run_heavy_slot.sh のパス（argv[1]）",
#   "戻り値": "なし（unittest の終了コードで成否を返す）",
#   "エラー": "どれか1件でも失敗すると非0で終了する",
#   "補足": ["taskset と flock が必要", "一時ディレクトリに結果を書き、終了時に消す"]
# }
from __future__ import annotations

import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

# 合成の学習コマンド。最小点は log10(lr) = -3.2 で、最小値は 0.05。
SYNTHETIC_TRAINER = (
    "import sys, json, math; "
    "lr = float(sys.argv[1]); "
    "print('training step done'); "
    "print(json.dumps({'val_loss': (math.log10(lr) + 3.2) ** 2 + 0.05}))"
)

RUNNER: Path


# {
#   "責務": "1件の job.json を書き、実行器を起動して結果を返す",
#   "処理": ["job.json を書く", "run_heavy_slot.sh を起動する", "終了コードと標準出力を返す"],
#   "引数": {"workdir": "一時ディレクトリ", "name": "ジョブ名（ディレクトリ名に使う）", "command": "学習コマンド", "env": "追加の環境変数"},
#   "戻り値": {"completed": "subprocess の結果", "results_dir": "result.json を置くディレクトリ"},
#   "副作用": {"ファイル": "workdir/name/job.json を作る", "プロセス": "run_heavy_slot.sh を1回起動する"},
#   "補足": ["ロックファイルは workdir の中に作り、他の試験と共有しない"]
# }
def run_job(
    workdir: Path, name: str, command: list[str], env: dict[str, str]
) -> tuple[subprocess.CompletedProcess, Path]:
    job_dir = workdir / name
    job_dir.mkdir(parents=True)
    results_dir = job_dir / "results"
    job_path = job_dir / "job.json"
    job_path.write_text(
        json.dumps({"command": command, "results_dir": str(results_dir), "seed": 7}),
        encoding="utf-8",
    )
    run_env = {
        "PATH": "/usr/bin:/bin:/usr/local/bin",
        "KADOKA_HEAVY_SLOT_LOCK": str(workdir / "slot.lock"),
    }
    run_env.update(env)
    completed = subprocess.run(
        ["sh", str(RUNNER), str(job_path)],
        capture_output=True,
        env=run_env,
        check=False,
    )
    return completed, results_dir


class HeavySlotTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.workdir = Path(self._tmp.name)

    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": "成功ケースで学習率が最小点の近くに選ばれ、result.json が完全に書かれることを検査する",
    #   "処理": ["合成学習コマンドでジョブを実行する", "終了コード 0 を確かめる", "log10(lr) が -3.2 に近いことを確かめる", "履歴が 9 + 2 + 反復回数の件数であることを確かめる", "result.json の必須キーを確かめる"],
    #   "引数": {},
    #   "戻り値": "なし",
    #   "エラー": "どれか外れると AssertionError"
    # }
    def test_success_selects_learning_rate_and_writes_result(self) -> None:
        completed, results_dir = run_job(
            self.workdir,
            "success",
            [sys.executable, "-c", SYNTHETIC_TRAINER, "{lr}"],
            {},
        )
        self.assertEqual(
            completed.returncode, 0, completed.stderr.decode("utf-8", "replace")
        )
        result = json.loads((results_dir / "result.json").read_text(encoding="utf-8"))
        self.assertEqual(result["exit_code"], 0)
        self.assertIsNone(result["error"])
        self.assertEqual(result["seed"], 7)
        self.assertIn("training step done", result["stdout_tail"])
        # 学習率は対数スケールで最小点 -3.2 の近くに入る（黄金分割の幅 0.01 以内）
        self.assertLess(abs(result["learning_rate"] - 10**-3.2) / 10**-3.2, 0.03)
        self.assertLess(result["validation_loss"], 0.06)
        self.assertEqual(len(result["search_history"]), 9 + 2 + 12)
        for key in ("started_utc", "finished_utc", "command"):
            self.assertIn(key, result)
        self.assertTrue(
            re.fullmatch(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z", result["started_utc"])
        )

    # {
    #   "責務": "学習コマンドが非0で終了した時、その終了コードが実行器と result.json に残ることを検査する",
    #   "処理": ["終了コード 7 で失敗する学習コマンドを実行する", "実行器の終了コードが 7 であることを確かめる", "result.json の exit_code と error を確かめる", "失敗した試行の標準出力が残ることを確かめる"],
    #   "引数": {},
    #   "戻り値": "なし",
    #   "エラー": "どれか外れると AssertionError"
    # }
    def test_failure_is_recorded_and_not_swallowed(self) -> None:
        failing = "import sys; print('boom'); sys.exit(7)"
        completed, results_dir = run_job(
            self.workdir, "failure", [sys.executable, "-c", failing, "{lr}"], {}
        )
        self.assertEqual(completed.returncode, 7)
        result = json.loads((results_dir / "result.json").read_text(encoding="utf-8"))
        self.assertEqual(result["exit_code"], 7)
        self.assertIsNotNone(result["error"])
        self.assertIsNone(result["learning_rate"])
        self.assertIn("boom", result["stdout_tail"])
        # 最初の試行で失敗したため、探索は1件で打ち切られる
        self.assertEqual(len(result["search_history"]), 1)

    # {
    #   "責務": "別のジョブがロックを保持している間の起動が終了コード 75 で拒否され、保持が解けた後は成功することを検査する",
    #   "処理": ["ロックを保持するプロセスを起動し、取得の完了を待つ", "実行器の終了コードが 75 であることを確かめる", "result.json が作られていないことを確かめる", "保持プロセスを終了させ、同じジョブが成功することを確かめる"],
    #   "引数": {},
    #   "戻り値": "なし",
    #   "副作用": {"プロセス": "保持プロセスを起動し、試験の最後に終了させる"},
    #   "エラー": "どれか外れると AssertionError"
    # }
    def test_lock_rejects_concurrent_job_then_releases(self) -> None:
        lock_path = self.workdir / "slot.lock"
        holder = subprocess.Popen(
            # exec で sleep に置き換え、kill した時にロックを持つ子プロセスを残さない
            ["sh", "-c", f"exec 9>'{lock_path}'; flock 9; echo ready; exec sleep 120"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            assert holder.stdout is not None
            ready = holder.stdout.readline().decode("utf-8").strip()
            self.assertEqual(ready, "ready")
            command = [sys.executable, "-c", SYNTHETIC_TRAINER, "{lr}"]
            completed, results_dir = run_job(self.workdir, "locked", command, {})
            self.assertEqual(
                completed.returncode, 75, completed.stderr.decode("utf-8", "replace")
            )
            self.assertFalse((results_dir / "result.json").exists())
        finally:
            holder.kill()
            holder.wait()
            # 保持プロセスのパイプを閉じ、ResourceWarning を残さない
            for pipe in (holder.stdout, holder.stderr):
                if pipe is not None:
                    pipe.close()
        completed, results_dir = run_job(self.workdir, "after_release", command, {})
        self.assertEqual(
            completed.returncode, 0, completed.stderr.decode("utf-8", "replace")
        )
        self.assertTrue((results_dir / "result.json").exists())


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("使い方: heavy_slot_test.py <run_heavy_slot.sh>", file=sys.stderr)
        sys.exit(2)
    RUNNER = Path(sys.argv[1])
    unittest.main(argv=[sys.argv[0]], verbosity=2)
