"""cycle_launch.py の契機・学習データ・学習コマンド・状態更新を検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import cycle_launch  # noqa: E402

# 学習コマンドの代わりに使う、終了コードだけを決める小さな Python 片。学習器ではない。
OK_CMD = json.dumps([sys.executable, "-c", "pass"])
FAIL_CMD = json.dumps([sys.executable, "-c", "import sys; sys.exit(3)"])
SLOW_CMD = json.dumps([sys.executable, "-c", "import time; time.sleep(30)"])
# CMake でビルドした公開 CLI。CTest が設定する。
PUBLISH_CLI = os.environ.get("KADOKA_DATASET_PUBLISH_CLI", "")


# {
#   "責務": {"run_cli": "CLI を引数で実行し、終了コードと標準出力・標準エラーを返す"},
#   "処理": ["main を呼び、標準出力と標準エラーを捕まえる"],
#   "引数": {"argv": "main に渡す引数の配列"},
#   "戻り値": {"code": "終了コード", "out": "標準出力", "err": "標準エラー"},
#   "副作用": {}
# }
def run_cli(argv: list[str]) -> tuple[int, str, str]:
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = cycle_launch.main(argv)
    return code, out.getvalue(), err.getvalue()


# {
#   "責務": {"make_case": "一時フォルダに状態・対局データ・記録の入力一式を作る"},
#   "処理": ["games.jsonl を 2 局で書く", "状態 JSON を書く", "ロックと時間上限の環境変数の辞書を返す"],
#   "引数": {"root": "作業用の一時フォルダ", "finished": "終了した局数の累計", "last": "前回起動時の累計", "policy": "契機の方式"},
#   "戻り値": {"argv": "cycle_launch に渡す引数", "env": "学習枠と時間上限の環境変数"},
#   "副作用": {"ファイル": "作業用フォルダに入力を書く"}
# }
def make_case(root: Path, finished: int, last: int, policy: str, train_cmd: str, every_n: str | None = None) -> dict:
    games = root / "games.jsonl"
    games.write_text(
        json.dumps({"moves": ["7g7f", "3c3d"], "result": "sente_win", "reason": "mate", "plies": 2}) + "\n"
        + json.dumps({"moves": ["2g2f"], "result": "gote_win", "reason": "resign", "plies": 1}) + "\n",
        encoding="utf-8",
    )
    state = root / "state.json"
    state.write_text(json.dumps({"finished_games_total": finished, "last_trigger_total": last}), encoding="utf-8")
    argv = [
        "--state", str(state), "--policy", policy,
        "--games-file", str(games), "--out-dir", str(root / "data"),
        "--dataset-id", "launch_case_1", "--license", "internal-test", "--role", "training",
        "--train-cmd", train_cmd, "--record", str(root / "record.jsonl"),
        "--registry-dir", str(root / "registry"), "--registry-cli", PUBLISH_CLI,
    ]
    if every_n is not None:
        argv += ["--every-n", every_n]
    env = {
        "KADOKA_LEARN_LOCK": str(root / "slot.lock"),
        "KADOKA_LEARN_CORE": "0",
        "KADOKA_LEARN_TIME_LIMIT_SEC": "20",
    }
    return {"argv": argv, "env": env, "state": state, "record": root / "record.jsonl"}


class LaunchTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "公開 CLI の指定が無ければ、理由を示して失敗させる"},
    #   "処理": ["環境変数の実行ファイルがあるか確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def setUp(self) -> None:
        self.assertTrue(Path(PUBLISH_CLI).is_file(), "KADOKA_DATASET_PUBLISH_CLI にビルドした kadoka_dataset_publish を指定してください")

    # {
    #   "責務": {"test_dataset_is_published_and_reused_on_retry": "Registry への公開と、学習失敗後の再起動で同じ内容を再利用することを確かめる"},
    #   "処理": ["学習が失敗する起動で公開する", "別の dataset_id で再起動する", "Registry の manifest が 1 件で、記録が最初の ID を指すことを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_dataset_is_published_and_reused_on_retry(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            case = make_case(root, finished=2, last=0, policy="per_game", train_cmd=FAIL_CMD)
            with mock.patch.dict(os.environ, case["env"]):
                self.assertEqual(run_cli(case["argv"])[0], 3)
                argv = list(case["argv"])
                argv[argv.index("launch_case_1")] = "launch_case_2"
                argv[argv.index(FAIL_CMD)] = OK_CMD
                code, out, err = run_cli(argv)
            self.assertEqual(code, 0, err)
            self.assertEqual(json.loads(out)["registry_dataset_id"], "launch_case_1")
            self.assertEqual([p.name for p in (root / "registry").glob("*.manifest")], ["launch_case_1.manifest"])

    # {
    #   "責務": {"test_leak_stops_before_training": "評価用に公開済みの対局を学習に使うと、学習せず終了コード 3 になることを確かめる"},
    #   "処理": ["同じ対局を benchmark で公開する", "別の ID の training で起動する", "終了コード 3、記録なし、累計不変を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_leak_stops_before_training(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=2, last=0, policy="per_game", train_cmd=OK_CMD)
            evaluation = list(case["argv"])
            evaluation[evaluation.index("training")] = "benchmark"
            with mock.patch.dict(os.environ, case["env"]):
                self.assertEqual(run_cli(evaluation)[0], 0)
                case["state"].write_text(json.dumps({"finished_games_total": 4, "last_trigger_total": 2}), encoding="utf-8")
                case["record"].unlink()
                argv = list(case["argv"])
                argv[argv.index("launch_case_1")] = "launch_case_2"
                # 評価用と一部だけ重なる内容にする。
                with (Path(tmp) / "games.jsonl").open("a", encoding="utf-8") as games:
                    games.write(json.dumps({"moves": ["5g5f"], "result": "draw", "reason": "max_plies", "plies": 1}) + "\n")
                code, _, err = run_cli(argv)
            self.assertEqual(code, 3)
            self.assertIn("leak", err)
            self.assertFalse(case["record"].exists())
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 2)

    # {
    #   "責務": {"test_no_trigger_keeps_state": "契機に達していないとき、終了コード 1 で何も書かないことを確かめる"},
    #   "処理": ["累計 1、前回 0、N=5 の every_n で起動する", "終了コード 1、状態不変、学習データなしを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力を書く"}
    # }
    def test_no_trigger_keeps_state(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=1, last=0, policy="every_n", train_cmd=OK_CMD, every_n="5")
            with mock.patch.dict(os.environ, case["env"]):
                code, out, _ = run_cli(case["argv"])
            self.assertEqual(code, 1)
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 0)
            self.assertFalse((Path(tmp) / "data").exists())

    # {
    #   "責務": {"test_per_game_success_updates_state": "終局ごとの契機で、データ書き出し・学習コマンド成功・累計更新を確かめる"},
    #   "処理": ["累計 2、前回 0 の per_game で起動する", "終了コード 0、累計 2、データと記録の存在を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_per_game_success_updates_state(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=2, last=0, policy="per_game", train_cmd=OK_CMD)
            with mock.patch.dict(os.environ, case["env"]):
                code, out, err = run_cli(case["argv"])
            self.assertEqual(code, 0, err)
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 2)
            self.assertTrue((Path(tmp) / "data" / "launch_case_1.manifest.json").exists())
            record = json.loads(case["record"].read_text(encoding="utf-8").splitlines()[0])
            self.assertEqual(record["exit_code"], 0)
            self.assertEqual(record["dataset_id"], "launch_case_1")

    # {
    #   "責務": {"test_every_n_triggers_at_n": "N 局ごとの契機で、N に達したときだけ起動することを確かめる"},
    #   "処理": ["累計 5、前回 0、N=5 で起動する", "終了コード 0 と累計 5 の更新を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_every_n_triggers_at_n(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=5, last=0, policy="every_n", train_cmd=OK_CMD, every_n="5")
            with mock.patch.dict(os.environ, case["env"]):
                code, _, err = run_cli(case["argv"])
            self.assertEqual(code, 0, err)
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 5)

    # {
    #   "責務": {"test_train_failure_keeps_state": "学習コマンドが失敗したとき、終了コード 3 で累計を更新しないことを確かめる"},
    #   "処理": ["失敗する学習コマンドで起動する", "終了コード 3、累計不変、記録に失敗の終了コードを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_train_failure_keeps_state(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=2, last=0, policy="per_game", train_cmd=FAIL_CMD)
            with mock.patch.dict(os.environ, case["env"]):
                code, _, _ = run_cli(case["argv"])
            self.assertEqual(code, 3)
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 0)
            record = json.loads(case["record"].read_text(encoding="utf-8").splitlines()[0])
            self.assertEqual(record["exit_code"], 3)

    # {
    #   "責務": {"test_time_limit_keeps_state": "時間上限を超えたとき、終了コード 3 で累計を更新しないことを確かめる"},
    #   "処理": ["上限 1 秒の環境で長い学習コマンドを起動する", "終了コード 3、timed_out の記録、累計不変を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く", "プロセス": "学習コマンドを 1 回起動し、上限で kill する"}
    # }
    def test_time_limit_keeps_state(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            case = make_case(Path(tmp), finished=2, last=0, policy="per_game", train_cmd=SLOW_CMD)
            env = dict(case["env"], KADOKA_LEARN_TIME_LIMIT_SEC="1")
            with mock.patch.dict(os.environ, env):
                code, _, _ = run_cli(case["argv"])
            self.assertEqual(code, 3)
            self.assertEqual(json.loads(case["state"].read_text(encoding="utf-8"))["last_trigger_total"], 0)
            record = json.loads(case["record"].read_text(encoding="utf-8").splitlines()[0])
            self.assertTrue(record["timed_out"])

    # {
    #   "責務": {"test_bad_inputs_are_rejected": "学習コマンドと N の不備を、終了コード 2 で拒否することを確かめる"},
    #   "処理": ["空の配列の学習コマンドを拒否する", "every_n のない every_n を拒否する", "per_game に N を渡すと拒否する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力を書く"}
    # }
    def test_bad_inputs_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with mock.patch.dict(os.environ, {}):
                empty = make_case(root, finished=2, last=0, policy="per_game", train_cmd="[]")
                self.assertEqual(run_cli(empty["argv"])[0], 2)
                no_n = make_case(root, finished=5, last=0, policy="every_n", train_cmd=OK_CMD)
                self.assertEqual(run_cli(no_n["argv"])[0], 2)
                with_n = make_case(root, finished=2, last=0, policy="per_game", train_cmd=OK_CMD, every_n="2")
                self.assertEqual(run_cli(with_n["argv"])[0], 2)

    # {
    #   "責務": {"test_parse_train_cmd_rules": "学習コマンドの形式の検査を確かめる"},
    #   "処理": ["正しい配列を通す", "文字列・空要素・非文字列の要素を拒否する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_parse_train_cmd_rules(self) -> None:
        self.assertEqual(cycle_launch.parse_train_cmd('["python3", "train.py"]'), ["python3", "train.py"])
        for bad in ('"python3"', "[]", '["", "x"]', "[1]", "not json"):
            with self.subTest(bad=bad), self.assertRaises(cycle_launch.LaunchError):
                cycle_launch.parse_train_cmd(bad)


if __name__ == "__main__":
    unittest.main()
