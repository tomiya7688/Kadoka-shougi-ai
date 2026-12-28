"""export_games.py の CLI と書き出し結果を検査する unittest。"""

from __future__ import annotations

import contextlib
import hashlib
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_dataset を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_dataset"))

import export_games  # noqa: E402

BASE_ARGS = ["--dataset-id", "sample_set-1", "--license", "CC-BY-4.0", "--role", "training"]


# {
#   "責務": {"run_cli": "CLI を実行し、終了コードと標準エラーを返す"},
#   "処理": ["標準エラーを捕捉する", "argparse の終了(SystemExit)を終了コードへ変換する"],
#   "引数": {"argv": "CLI へ渡す引数"},
#   "戻り値": {"result": "(終了コード, 標準エラーの文字列)"}
# }
def run_cli(argv: list[str]) -> tuple[int, str]:
    err = io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        try:
            code = export_games.main(argv)
        except SystemExit as exit_info:
            code = int(exit_info.code or 0)
    return code, err.getvalue()


class ExportGamesTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリと入力 games.jsonl を用意する"},
    #   "処理": ["一時ディレクトリを作る", "moves あり2局・moves なし1局・長さ不一致1局の入力を書く"]
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.games_path = self.root / "games.jsonl"
        self.out_dir = self.root / "out"
        rows = [
            {"moves": ["7g7f", "3c3d"], "result": "sente_win", "reason": "mate", "plies": 2, "opening_moves": []},
            {"moves": ["2g2f"], "result": "gote_win", "reason": "resign", "plies": 1, "opening_moves": []},
            {"result": "draw", "reason": "impasse", "plies": 10},
            {"moves": ["7g7f", "3c3d", "2g2f"], "result": "draw", "reason": "max", "plies": 2},
        ]
        self.games_path.write_text("\n".join(json.dumps(r, ensure_ascii=False) for r in rows) + "\n", encoding="utf-8")

    # {
    #   "責務": {"tearDown": "一時ディレクトリを削除する"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"test_exports_valid_games_and_manifest": "対象行だけが書き出され、マニフェストに件数とハッシュが入ることを確かめる"},
    #   "処理": ["CLI を実行する", "出力2行・キーを確かめる", "skipped_count=2 を確かめる", "sha256 が出力ファイルと一致するか確かめる"]
    # }
    def test_exports_valid_games_and_manifest(self) -> None:
        code, err = run_cli([str(self.games_path), "--out-dir", str(self.out_dir), *BASE_ARGS])
        self.assertEqual(code, 0, err)

        games_out = self.out_dir / "sample_set-1.games.jsonl"
        manifest_out = self.out_dir / "sample_set-1.manifest.json"
        data = games_out.read_bytes()
        lines = data.decode("utf-8").splitlines()
        self.assertEqual(len(lines), 2)
        for line in lines:
            self.assertEqual(list(json.loads(line).keys()), ["moves", "result", "reason", "plies"])

        manifest = json.loads(manifest_out.read_text(encoding="utf-8"))
        self.assertEqual(manifest["dataset_id"], "sample_set-1")
        self.assertEqual(manifest["source_type"], "self_play")
        self.assertEqual(manifest["generation"], 0)
        self.assertEqual(manifest["license"], "CC-BY-4.0")
        self.assertEqual(manifest["role"], "training")
        self.assertEqual(manifest["game_count"], 2)
        self.assertEqual(manifest["skipped_count"], 2)
        self.assertEqual(manifest["games_file_sha256"], hashlib.sha256(data).hexdigest())
        self.assertRegex(manifest["created_at"], r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")
        self.assertNotIn("generator_model_id", manifest)
        self.assertNotIn("opponent_model_id", manifest)

    # {
    #   "責務": {"test_records_generator_and_opponent_pairs": "生成モデルと相手を対で指定した時だけ記録されることを確かめる"},
    #   "処理": ["両方の対を付けて実行する", "マニフェストに4項目が入ることを確かめる"]
    # }
    def test_records_generator_and_opponent_pairs(self) -> None:
        extra = [
            "--generator-id", "gen_a", "--generator-version", "v1",
            "--opponent-id", "opp-b", "--opponent-version", "v2",
        ]
        code, err = run_cli([str(self.games_path), "--out-dir", str(self.out_dir), *BASE_ARGS, *extra])
        self.assertEqual(code, 0, err)
        manifest = json.loads((self.out_dir / "sample_set-1.manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["generator_model_id"], "gen_a")
        self.assertEqual(manifest["generator_model_version"], "v1")
        self.assertEqual(manifest["opponent_model_id"], "opp-b")
        self.assertEqual(manifest["opponent_model_version"], "v2")

    # {
    #   "責務": {"test_rejects_invalid_arguments": "不正な引数がそれぞれエラーになり、ファイルを作らないことを確かめる"},
    #   "処理": ["不正な引数を1件ずつ実行する", "終了コードが0以外であることを確かめる", "出力先が作られていないことを確かめる"]
    # }
    def test_rejects_invalid_arguments(self) -> None:
        cases = {
            "id に大文字": ["--dataset-id", "Bad", "--license", "x", "--role", "training"],
            "id が129文字": ["--dataset-id", "a" * 129, "--license", "x", "--role", "training"],
            "id が予約名": ["--dataset-id", "con", "--license", "x", "--role", "training"],
            "license が空": ["--dataset-id", "ok", "--license", "", "--role", "training"],
            "generator の片方だけ": ["--dataset-id", "ok", "--license", "x", "--role", "training", "--generator-id", "g"],
            "opponent の片方だけ": ["--dataset-id", "ok", "--license", "x", "--role", "training", "--opponent-version", "v"],
            "parent 指定": ["--dataset-id", "ok", "--license", "x", "--role", "training", "--parent-dataset-id", "p"],
        }
        for name, extra in cases.items():
            with self.subTest(case=name):
                out_dir = self.root / f"out_{len(name)}"
                code, _ = run_cli([str(self.games_path), "--out-dir", str(out_dir), *extra])
                self.assertNotEqual(code, 0)
                self.assertFalse(out_dir.exists())

    # {
    #   "責務": {"test_all_skipped_writes_nothing": "全行が対象外のとき終了コード1で、ファイルを作らないことを確かめる"},
    #   "処理": ["moves なしだけの入力を作る", "CLI を実行する", "終了コード1と出力なしを確かめる"]
    # }
    def test_all_skipped_writes_nothing(self) -> None:
        skipped_path = self.root / "skipped.jsonl"
        skipped_path.write_text('{"result": "draw", "plies": 3}\n', encoding="utf-8")
        code, _ = run_cli([str(skipped_path), "--out-dir", str(self.out_dir), *BASE_ARGS])
        self.assertEqual(code, 1)
        self.assertFalse(self.out_dir.exists())

    # {
    #   "責務": {"test_does_not_overwrite_existing_output": "既存の出力を上書きせずエラーにすることを確かめる"},
    #   "処理": ["1回目の書き出しを行う", "同じ dataset_id で2回目を実行する", "エラーと既存内容の維持を確かめる"]
    # }
    def test_does_not_overwrite_existing_output(self) -> None:
        code, _ = run_cli([str(self.games_path), "--out-dir", str(self.out_dir), *BASE_ARGS])
        self.assertEqual(code, 0)
        before = (self.out_dir / "sample_set-1.manifest.json").read_bytes()
        code, _ = run_cli([str(self.games_path), "--out-dir", str(self.out_dir), *BASE_ARGS])
        self.assertEqual(code, 1)
        self.assertEqual((self.out_dir / "sample_set-1.manifest.json").read_bytes(), before)

    # {
    #   "責務": {"test_records_league_config": "対局規則が manifest に入り、識別子の不一致は拒否することを確かめる（#548）"},
    #   "処理": ["規則付きの行を書き出して manifest を確かめる", "識別子を壊した行がエラーになることを確かめる"]
    # }
    def test_records_league_config(self) -> None:
        text = '{"schema":"league_config.v1"}'
        value = 14695981039346656037
        for byte in text.encode("utf-8"):
            value = ((value ^ byte) * 1099511628211) % (1 << 64)
        row = {"moves": [], "result": "draw", "reason": "repetition", "plies": 0,
               "league_config": text, "league_config_hash": f"fnv1a64:{value:016x}"}
        path = self.root / "league.jsonl"
        path.write_text(json.dumps(row) + "\n", encoding="utf-8")
        code, _ = run_cli([str(path), "--out-dir", str(self.out_dir), *BASE_ARGS])
        self.assertEqual(code, 0)
        manifest = json.loads((self.out_dir / "sample_set-1.manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["league_configs"], [{"hash": row["league_config_hash"], "config": text}])

        row["league_config_hash"] = "fnv1a64:0000000000000000"
        path.write_text(json.dumps(row) + "\n", encoding="utf-8")
        code, _ = run_cli([str(path), "--out-dir", str(self.root / "broken"), *BASE_ARGS])
        self.assertEqual(code, 1)


if __name__ == "__main__":
    unittest.main()
