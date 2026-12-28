"""learning_cycle_record.py の記録と採用判定を検査する unittest。"""

from __future__ import annotations

import contextlib
import hashlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import learning_cycle_record  # noqa: E402


# {
#   "責務": {"write_summary_case": "合成した summary.json と games.jsonl を、フォルダに書き出す"},
#   "処理": ["局の結果から a_win の数を数える", "games.jsonl を1局1行で書く", "summary.json を書く"],
#   "引数": {"folder": "書き出し先フォルダ", "a_wins": "a が勝った局数", "games": "局数", "time_forfeits": "a が時間切れで負けた局数"},
#   "戻り値": {"summary_path": "書き出した summary.json のパス"},
#   "副作用": {"folder": "summary.json と games.jsonl を作る"}
# }
def write_summary_case(folder: Path, a_wins: int, games: int, time_forfeits: int = 0) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    rows = []
    for i in range(games):
        if i < a_wins:
            rows.append({"result": "a_win", "reason": "checkmate"})
        elif i < a_wins + time_forfeits:
            rows.append({"result": "b_win", "reason": "time_forfeit"})
        else:
            rows.append({"result": "b_win", "reason": "checkmate"})
    with open(folder / "games.jsonl", "w", encoding="utf-8") as f:
        for row in rows:
            f.write(json.dumps(row, ensure_ascii=False) + "\n")
    summary_path = folder / "summary.json"
    summary_path.write_text(
        json.dumps({"games": games, "a_win": a_wins}, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    return summary_path


# {
#   "責務": {"write_manifest": "合成した dataset の manifest.json を書き出す"},
#   "処理": ["dataset_id と games_file_sha256 を持つ辞書を JSON にする"],
#   "引数": {"path": "書き出し先のパス", "content": "書き出す辞書"},
#   "戻り値": {"path": "書き出した manifest.json のパス"},
#   "副作用": {"path": "manifest.json を作る"}
# }
def write_manifest(path: Path, content: dict) -> Path:
    path.write_text(json.dumps(content, ensure_ascii=False, indent=2), encoding="utf-8")
    return path


# {
#   "責務": {"run_main": "CLI の main を実行し、終了コード・標準出力・標準エラーを取る"},
#   "処理": ["標準出力と標準エラーを捕まえる", "main を呼ぶ"],
#   "引数": {"argv": "コマンドライン引数の列"},
#   "戻り値": {"result": "終了コード、標準出力、標準エラーを持つ辞書"},
#   "エラー": {}
# }
def run_main(argv: list[str]) -> dict:
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = learning_cycle_record.main(argv)
    return {"code": code, "stdout": out.getvalue(), "stderr": err.getvalue()}


# {
#   "責務": {"sha256_of": "ファイルの内容から SHA-256 を計算する（検査用の独立した計算）"},
#   "処理": ["ファイルをバイト列で読む", "hashlib で SHA-256 を求める"],
#   "引数": {"path": "ファイルのパス"},
#   "戻り値": {"digest": "64文字の16進文字列"},
#   "エラー": {}
# }
def sha256_of(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


class LearningCycleRecordTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "各テストで使う一時フォルダと、既定の入力を作る"},
    #   "処理": ["一時ディレクトリを作る", "manifest と before・after の summary を作る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"tmp": "一時ディレクトリを作る（tearDown で消す）"}
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        self.manifest = write_manifest(
            self.tmp / "ds.manifest.json",
            {
                "dataset_id": "ds_test",
                "games_file_sha256": "a" * 64,
                "game_count": 10,
                "license": "test",
                "role": "training",
            },
        )
        self.out = self.tmp / "record.json"

    # {
    #   "責務": {"tearDown": "一時フォルダを消す"},
    #   "処理": ["一時ディレクトリを閉じて消す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"tmp": "一時ディレクトリを削除する"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"cli": "必須の引数を揃えた CLI 引数の列を作る"},
    #   "処理": ["既定の値で引数を組み立てる", "上書き指定があれば置き換える"],
    #   "引数": {"before": "学習前 summary.json", "after": "学習後 summary.json", "overrides": "置き換える引数の辞書"},
    #   "戻り値": {"argv": "引数の列"},
    #   "エラー": {}
    # }
    def cli(self, before: Path, after: Path, **overrides) -> list[str]:
        values = {
            "--dataset-manifest": str(self.manifest),
            "--checkpoint-id": "ckpt-001",
            "--before": str(before),
            "--after": str(after),
            "--metric": "win_rate",
            "--min-gain": "0.1",
            "--min-games": "5",
            "--out": str(self.out),
        }
        for key, value in overrides.items():
            values["--" + key.replace("_", "-")] = value
        argv: list[str] = []
        for key, value in values.items():
            if value is None:
                continue
            argv += [key, value]
        return argv

    def test_adopt_writes_record_and_returns_zero(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        result = run_main(self.cli(before, after))
        self.assertEqual(result["code"], 0, result["stderr"])
        record = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual(record["judgement"]["decision"], "adopt")
        self.assertEqual(record["judgement"]["metric"], "win_rate")
        self.assertAlmostEqual(record["judgement"]["gain"], 0.4)
        self.assertEqual(record["judgement"]["games_before"], 10)
        self.assertEqual(record["judgement"]["games_after"], 10)
        self.assertEqual(record["dataset"]["dataset_id"], "ds_test")
        self.assertEqual(record["dataset"]["games_file_sha256"], "a" * 64)
        self.assertEqual(record["checkpoint_id"], "ckpt-001")
        self.assertEqual(record["inputs"]["metric"], "win_rate")
        self.assertEqual(record["inputs"]["min_gain"], 0.1)
        self.assertEqual(record["inputs"]["min_games"], 5)
        self.assertIn("created_at", record)
        self.assertTrue(record["created_at"].endswith("+00:00"))

    def test_reject_records_decision_reject_and_returns_one(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=7, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=3, games=10)
        result = run_main(self.cli(before, after))
        self.assertEqual(result["code"], 1, result["stderr"])
        record = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual(record["judgement"]["decision"], "reject")
        self.assertLess(record["judgement"]["gain"], 0)
        # 採用扱いの項目を作らないことを確かめる。
        self.assertNotIn("adopted", record)
        self.assertNotIn('"adopt"', json.dumps(record, ensure_ascii=False))

    def test_undetermined_still_writes_record_and_returns_two(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        result = run_main(self.cli(before, after, min_games="20"))
        self.assertEqual(result["code"], 2, result["stderr"])
        record = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual(record["judgement"]["decision"], "undetermined")
        self.assertIsNone(record["judgement"]["gain"])

    def test_existing_out_is_not_overwritten(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        self.out.write_text("keep", encoding="utf-8")
        result = run_main(self.cli(before, after))
        self.assertEqual(result["code"], 2)
        self.assertIn("上書きしません", result["stderr"])
        self.assertEqual(self.out.read_text(encoding="utf-8"), "keep")

    def test_missing_manifest_is_error_and_no_record(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        argv = self.cli(before, after)
        argv[argv.index("--dataset-manifest") + 1] = str(self.tmp / "missing.manifest.json")
        result = run_main(argv)
        self.assertEqual(result["code"], 2)
        self.assertIn("エラー", result["stderr"])
        self.assertFalse(self.out.exists())

    def test_manifest_missing_item_is_error_and_no_record(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        incomplete = write_manifest(self.tmp / "incomplete.manifest.json", {"dataset_id": "ds_test"})
        argv = self.cli(before, after)
        argv[argv.index("--dataset-manifest") + 1] = str(incomplete)
        result = run_main(argv)
        self.assertEqual(result["code"], 2)
        self.assertIn("games_file_sha256", result["stderr"])
        self.assertFalse(self.out.exists())

    def test_empty_checkpoint_id_is_error_and_no_record(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        for value in ("", "   "):
            result = run_main(self.cli(before, after, checkpoint_id=value))
            self.assertEqual(result["code"], 2)
            self.assertIn("--checkpoint-id", result["stderr"])
            self.assertFalse(self.out.exists())

    def test_summary_sha256_matches_recomputed_value(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        result = run_main(self.cli(before, after))
        self.assertEqual(result["code"], 0, result["stderr"])
        record = json.loads(self.out.read_text(encoding="utf-8"))
        self.assertEqual(record["inputs"]["before_summary_sha256"], sha256_of(before))
        self.assertEqual(record["inputs"]["after_summary_sha256"], sha256_of(after))
        manifest = json.loads(self.manifest.read_text(encoding="utf-8"))
        self.assertEqual(record["dataset"]["games_file_sha256"], manifest["games_file_sha256"])

    def test_negative_min_gain_is_rejected_by_parser(self) -> None:
        before = write_summary_case(self.tmp / "before", a_wins=3, games=10)
        after = write_summary_case(self.tmp / "after", a_wins=7, games=10)
        with self.assertRaises(SystemExit) as caught:
            run_main(self.cli(before, after, min_gain="-0.1"))
        self.assertEqual(caught.exception.code, 2)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
