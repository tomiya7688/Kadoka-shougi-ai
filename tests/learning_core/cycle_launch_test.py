"""cycle_launch.py（契機に従う学習コマンドの起動と記録）を検査する unittest（Issue #428）。"""

from __future__ import annotations

import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

# tools を import できるようにする（learning_core は相対 import を使うため）。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core import cycle_launch  # noqa: E402


# {
#   "責務": {"CycleLaunchTest": "契機が偽のときに起動しないこと、真のときに枠の中で起動して記録することを検査する"},
#   "処理": ["判定が偽なら起動も記録もしないことを調べる", "判定の項目が欠けたら ValueError にすることを調べる", "判定が真なら実際のプロセスを枠の中で起動し、記録が 1 行増えることを調べる"],
#   "副作用": {"ファイル": "一時ディレクトリにロックと記録を作る", "プロセス": "sys.executable を短く起動する"}
# }
class CycleLaunchTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="cycle_launch_"))
        self.lock = str(self.tmp / "slot.lock")
        self.record = str(self.tmp / "launch.jsonl")

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp, ignore_errors=True)

    # {
    #   "責務": {"test_not_due_does_not_launch": "trigger が偽なら起動せず、記録ファイルも作らないことを確かめる"},
    #   "処理": ["trigger 偽の判定で launch_if_due を呼ぶ", "launched が偽で reason が判定と同じことを調べる", "記録ファイルが無いことを調べる"],
    #   "副作用": {}
    # }
    def test_not_due_does_not_launch(self) -> None:
        decision = {"trigger": False, "reason": "局数が足りません"}
        out = cycle_launch.launch_if_due(
            decision, [sys.executable, "-c", "pass"], self.record, lock_path=self.lock, wait_sec=0
        )
        self.assertFalse(out["launched"])
        self.assertEqual(out["reason"], "局数が足りません")
        self.assertFalse(Path(self.record).exists())

    # {
    #   "責務": {"test_missing_keys_rejected": "判定に trigger か reason が無いとき ValueError になることを確かめる"},
    #   "処理": ["reason が無い判定で呼ぶ", "ValueError を期待する"],
    #   "副作用": {}
    # }
    def test_missing_keys_rejected(self) -> None:
        with self.assertRaises(ValueError):
            cycle_launch.launch_if_due({"trigger": True}, [sys.executable, "-c", "pass"], self.record)

    # {
    #   "責務": {"test_due_launches_and_records": "trigger が真なら枠の中で起動し、終了コードと理由を 1 行記録することを確かめる"},
    #   "処理": ["trigger 真の判定で python3 -c pass を起動する", "launched 真、exit_code 0、core が既定のコアであることを調べる", "記録が 1 行で、理由と exit_code を持つことを調べる"],
    #   "副作用": {"プロセス": "sys.executable を taskset と nice で 1 回起動する"}
    # }
    @unittest.skipUnless(
        shutil.which("taskset") and shutil.which("nice"),
        "Linux 以外では taskset が無いため skip（Issue #428）",
    )
    def test_due_launches_and_records(self) -> None:
        decision = {"trigger": True, "reason": "N 局に達しました"}
        out = cycle_launch.launch_if_due(
            decision,
            [sys.executable, "-c", "pass"],
            self.record,
            limit_sec=60.0,
            core=0,
            lock_path=self.lock,
            wait_sec=0,
            environ={},
        )
        self.assertTrue(out["launched"])
        self.assertEqual(out["exit_code"], 0)
        self.assertFalse(out["timed_out"])
        self.assertEqual(out["core"], 0)
        lines = Path(self.record).read_text(encoding="utf-8").splitlines()
        self.assertEqual(len(lines), 1)
        recorded = json.loads(lines[0])
        self.assertEqual(recorded["reason"], "N 局に達しました")
        self.assertEqual(recorded["exit_code"], 0)


if __name__ == "__main__":
    unittest.main()
