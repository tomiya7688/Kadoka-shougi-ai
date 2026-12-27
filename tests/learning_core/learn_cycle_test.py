"""learn_cycle.py（段階の順序・契機・採用判定・記録）と learn_slot.py（枠・コア固定・記録）を検査する unittest。"""

from __future__ import annotations

import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

# tools を import できるようにする（learning_core は相対 import を使うため）。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

from learning_core import learn_cycle  # noqa: E402
from learning_core import learn_slot  # noqa: E402


# {
#   "責務": {"LearnCycleTest": "学習サイクルの順序・契機・採用判定・記録の組み立てを検査する"},
#   "処理": ["段階の順序を調べる", "契機の判定を調べる", "採用と差し戻しを調べる", "記録の組み立てを調べる"],
#   "副作用": {}
# }
class LearnCycleTest(unittest.TestCase):
    # {
    #   "責務": {"test_next_step_follows_order": "段階が定められた順に進み、全部終わると None になることを確かめる"},
    #   "処理": ["空の並びから先頭を得る", "途中まで完了した並びから次を得る", "全段階完了で None を得る"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_next_step_follows_order(self) -> None:
        self.assertEqual(learn_cycle.next_step([]), "games")
        self.assertEqual(learn_cycle.next_step(["games", "dataset"]), "train")
        self.assertIsNone(learn_cycle.next_step(list(learn_cycle.CYCLE_STEPS)))

    # {
    #   "責務": {"test_next_step_rejects_out_of_order": "飛ばし・重複・未知の段階を拒否することを確かめる"},
    #   "処理": ["train から始まる並び、飛ばし、重複、未知の段階を渡し ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_next_step_rejects_out_of_order(self) -> None:
        bad_orders = [
            ["train"],
            ["games", "train"],
            ["games", "games"],
            ["games", "unknown"],
        ]
        for done in bad_orders:
            with self.subTest(done=done), self.assertRaises(ValueError):
                learn_cycle.next_step(done)

    # {
    #   "責務": {"test_should_trigger_game_end": "終局ごとの契機が終局イベントでだけ真になることを確かめる"},
    #   "処理": ["終局イベントで真、それ以外のイベントで偽を調べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_should_trigger_game_end(self) -> None:
        self.assertTrue(
            learn_cycle.should_trigger(learn_cycle.TRIGGER_GAME_END, "game_end", 0)
        )
        self.assertFalse(
            learn_cycle.should_trigger(learn_cycle.TRIGGER_GAME_END, "move", 0)
        )

    # {
    #   "責務": {"test_should_trigger_every_n": "N 局ごとの契機が局数で決まり、リアルタイムは偽になることを確かめる"},
    #   "処理": ["N 未満で偽、N ちょうどで真を調べる", "リアルタイムは偽を調べる", "N が 0 以下なら ValueError を期待する", "N が未指定なら ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_should_trigger_every_n(self) -> None:
        self.assertFalse(
            learn_cycle.should_trigger(
                learn_cycle.TRIGGER_EVERY_N, "game_end", 9, every_n=10
            )
        )
        self.assertTrue(
            learn_cycle.should_trigger(
                learn_cycle.TRIGGER_EVERY_N, "game_end", 10, every_n=10
            )
        )
        self.assertFalse(
            learn_cycle.should_trigger(
                learn_cycle.TRIGGER_REALTIME, "move", 100, every_n=10
            )
        )
        with self.assertRaises(ValueError):
            learn_cycle.should_trigger(
                learn_cycle.TRIGGER_EVERY_N, "game_end", 1, every_n=0
            )
        with self.assertRaises(ValueError):
            learn_cycle.should_trigger(learn_cycle.TRIGGER_EVERY_N, "game_end", 1)

    # {
    #   "責務": {"test_decide_adoption": "目的指標が上がり安全指標が許容内のときだけ採用することを確かめる"},
    #   "処理": ["両方満たす場合は adopt", "目的指標が上がらない場合は revert", "安全指標が許容を超えて下がる場合は revert"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_decide_adoption(self) -> None:
        before = {"target": 0.5, "safety": 0.9}
        adopted = learn_cycle.decide_adoption(
            before, {"target": 0.6, "safety": 0.9}, "target", {"safety": 0.0}
        )
        self.assertEqual(adopted["decision"], "adopt")
        flat = learn_cycle.decide_adoption(
            before, {"target": 0.5, "safety": 0.9}, "target", {"safety": 0.0}
        )
        self.assertEqual(flat["decision"], "revert")
        unsafe = learn_cycle.decide_adoption(
            before, {"target": 0.7, "safety": 0.8}, "target", {"safety": 0.05}
        )
        self.assertEqual(unsafe["decision"], "revert")
        within = learn_cycle.decide_adoption(
            before, {"target": 0.7, "safety": 0.87}, "target", {"safety": 0.05}
        )
        self.assertEqual(within["decision"], "adopt")

    # {
    #   "責務": {"test_decide_adoption_rejects_bad_input": "欠けた指標と負の許容量を拒否することを確かめる"},
    #   "処理": ["after に target が無い場合と、許容量が負の場合に ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_decide_adoption_rejects_bad_input(self) -> None:
        with self.assertRaises(ValueError):
            learn_cycle.decide_adoption({"target": 0.5}, {"other": 0.6}, "target", {})
        with self.assertRaises(ValueError):
            learn_cycle.decide_adoption(
                {"target": 0.5}, {"target": 0.6}, "target", {"x": -1.0}
            )

    # {
    #   "責務": {"test_build_cycle_record": "記録が再現に必要な項目をそろえることを確かめる"},
    #   "処理": ["判定を渡して記録を作り、データ・チェックポイント・指標・判定が入ることを調べる", "判定に reason が無いと ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_build_cycle_record(self) -> None:
        decision = {"decision": "adopt", "reason": "改善"}
        record = learn_cycle.build_cycle_record(
            "ds1",
            "ck0",
            "ck1",
            {"t": 0.5},
            {"t": 0.6},
            decision,
            learn_cycle.TRIGGER_GAME_END,
        )
        self.assertEqual(record["dataset_id"], "ds1")
        self.assertEqual(record["checkpoint_before"], "ck0")
        self.assertEqual(record["checkpoint_after"], "ck1")
        self.assertEqual(record["decision"], "adopt")
        self.assertEqual(record["steps"], list(learn_cycle.CYCLE_STEPS))
        with self.assertRaises(ValueError):
            learn_cycle.build_cycle_record(
                "ds1", "a", "b", {}, {}, {"decision": "adopt"}, "game_end"
            )


# {
#   "責務": {"LearnSlotTest": "学習の枠のコア固定・排他・結果記録を検査する"},
#   "処理": ["コア番号の読み取りを調べる", "コア固定のコマンドを調べる", "枠の排他と解放を調べる", "1 コアで実際に短いコマンドを走らせる"],
#   "副作用": {"ファイル": "一時ディレクトリにロックファイルと記録を作る", "プロセス": "taskset で短いコマンドを起動する"}
# }
class LearnSlotTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリを作る"},
    #   "処理": ["tempfile.mkdtemp で作業場所を作る"],
    #   "引数": {},
    #   "戻り値": [],
    #   "副作用": {"ファイル": "一時ディレクトリを作る"}
    # }
    def setUp(self) -> None:
        self.work = tempfile.mkdtemp(prefix="learn_slot_test_")
        self.lock_path = os.path.join(self.work, "slot.lock")

    # {
    #   "責務": {"tearDown": "一時ディレクトリを消す"},
    #   "処理": ["作った一時ディレクトリを削除する"],
    #   "引数": {},
    #   "戻り値": [],
    #   "副作用": {"ファイル": "一時ディレクトリを削除する"}
    # }
    def tearDown(self) -> None:
        shutil.rmtree(self.work, ignore_errors=True)

    # {
    #   "責務": {"test_core_from_environ": "コア番号の既定値と不正値の拒否を確かめる"},
    #   "処理": ["未設定で既定の 0 を得る", "2 を読む", "abc と -1 で ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_core_from_environ(self) -> None:
        self.assertEqual(learn_slot.core_from_environ({}), 0)
        self.assertEqual(learn_slot.core_from_environ({learn_slot.CORE_ENV: "2"}), 2)
        for text in ("abc", "-1"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                learn_slot.core_from_environ({learn_slot.CORE_ENV: text})

    # {
    #   "責務": {"test_build_pinned_command": "コア固定と nice の付いた引数の配列になることを確かめる"},
    #   "処理": ["core=1 と cmd を渡して taskset -c 1 nice -n 19 が前に付くことを調べる", "空の cmd で ValueError を期待する"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_build_pinned_command(self) -> None:
        argv = learn_slot.build_pinned_command(1, ["python3", "train.py"])
        self.assertEqual(argv[:6], ["taskset", "-c", "1", "nice", "-n", "19"])
        self.assertEqual(argv[6:], ["python3", "train.py"])
        with self.assertRaises(ValueError):
            learn_slot.build_pinned_command(0, [])

    # {
    #   "責務": {"test_slot_is_exclusive": "枠を取っている間は別の取得が待ち時間内に失敗し、解放後に取れることを確かめる"},
    #   "処理": ["1 つ目を取得する", "待ち 0 秒で 2 つ目の取得が SlotBusyError になることを調べる", "解放後に取得できることを調べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    def test_slot_is_exclusive(self) -> None:
        first = learn_slot.acquire_slot(self.lock_path, 0)
        try:
            with self.assertRaises(learn_slot.SlotBusyError):
                learn_slot.acquire_slot(self.lock_path, 0)
        finally:
            learn_slot.release_slot(first)
        second = learn_slot.acquire_slot(self.lock_path, 0)
        learn_slot.release_slot(second)

    # {
    #   "責務": {"test_run_in_slot_pins_core": "1 コアで短いコマンドが成功し、結果に core と終了コードが入ることを確かめる"},
    #   "処理": ["taskset で python3 -c pass を core 0 に固定して実行する", "終了コード 0、timed_out 偽、core 0 を調べる", "Linux 以外では taskset が無いため skip する（Issue #428）"],
    #   "引数": {},
    #   "戻り値": []
    # }
    @unittest.skipUnless(
        shutil.which("taskset") and shutil.which("nice"),
        "Linux 以外では taskset が無いため skip（Issue #428）",
    )
    def test_run_in_slot_pins_core(self) -> None:
        result = learn_slot.run_in_slot(
            [sys.executable, "-c", "pass"],
            limit_sec=60.0,
            core=0,
            lock_path=self.lock_path,
            wait_sec=0,
        )
        self.assertEqual(result["exit_code"], 0)
        self.assertFalse(result["timed_out"])
        self.assertEqual(result["core"], 0)
        record_path = os.path.join(self.work, "records.jsonl")
        learn_slot.append_result(record_path, result)
        with open(record_path, encoding="utf-8") as fp:
            self.assertEqual(len(fp.read().splitlines()), 1)

    # {
    #   "責務": {"test_run_in_slot_timeout_releases_slot": "時間上限を超えた学習が timed_out になり、枠が解放されて次の取得ができることを確かめる"},
    #   "処理": ["0.5 秒の上限で 30 秒の sleep を run_in_slot に渡す", "timed_out が真、exit_code が None であることを調べる", "待ち 0 秒の取得が成功する（枠が解放されている）ことを調べる"],
    #   "引数": {},
    #   "戻り値": []
    # }
    @unittest.skipUnless(
        shutil.which("taskset") and shutil.which("nice"),
        "Linux 以外では taskset が無いため skip（Issue #428）",
    )
    def test_run_in_slot_timeout_releases_slot(self) -> None:
        result = learn_slot.run_in_slot(
            [sys.executable, "-c", "import time; time.sleep(30)"],
            limit_sec=0.5,
            core=0,
            lock_path=self.lock_path,
            wait_sec=0,
        )
        self.assertTrue(result["timed_out"])
        self.assertIsNone(result["exit_code"])
        handle = learn_slot.acquire_slot(self.lock_path, 0)
        learn_slot.release_slot(handle)


if __name__ == "__main__":
    unittest.main()
