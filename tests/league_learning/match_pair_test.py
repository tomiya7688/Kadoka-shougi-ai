"""match_pair.py の学習前後の設定の作成と検査を確かめる unittest。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import match_pair  # noqa: E402

BASE = {
    "engines": {
        "a": {"name": "learner", "command": "<ENGINE_DIR>/engine", "options": {"EvalDir": "<EVAL_BEFORE>", "Threads": 1}},
        "b": {"name": "opponent", "command": "<ENGINE_DIR>/engine", "options": {"EvalDir": "<EVAL_OPP>", "Threads": 1}},
    },
    "match": {"games": 100, "seed": 1, "go": {"nodes": 20000}, "max_plies": 320, "opening_plies": 8, "jobs": 4},
}


# {
#   "責務": {"run_cli": "CLI を引数で実行し、終了コードと標準エラーを返す"},
#   "処理": ["main を呼び、標準エラーを捕まえる"],
#   "引数": {"argv": "main に渡す引数の配列"},
#   "戻り値": {"code": "終了コード", "err": "標準エラー"},
#   "副作用": {}
# }
def run_cli(argv: list[str]) -> tuple[int, str]:
    err = io.StringIO()
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
        code = match_pair.main(argv)
    return code, err.getvalue()


class MatchPairTest(unittest.TestCase):
    # {
    #   "責務": {"test_only_eval_dir_differs": "学習前後の設定で、評価先だけが違うことを確かめる"},
    #   "処理": ["2 つの設定を作る", "学習側の EvalDir だけが違い、match と相手が同じことを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_only_eval_dir_differs(self) -> None:
        before, after = match_pair.build_pair(BASE, "/eval/before", "/eval/after")
        self.assertEqual(before["engines"]["a"]["options"]["EvalDir"], "/eval/before")
        self.assertEqual(after["engines"]["a"]["options"]["EvalDir"], "/eval/after")
        self.assertEqual(before["match"], after["match"])
        self.assertEqual(before["engines"]["b"], after["engines"]["b"])
        self.assertEqual(BASE["engines"]["a"]["options"]["EvalDir"], "<EVAL_BEFORE>")

    # {
    #   "責務": {"test_rejects_same_or_missing": "評価先が同じ、空、または EvalDir が無い基の設定を拒否することを確かめる"},
    #   "処理": ["同じ評価先を拒否する", "空の評価先を拒否する", "EvalDir の無い基の設定を拒否する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {}
    # }
    def test_rejects_same_or_missing(self) -> None:
        with self.assertRaises(match_pair.MatchPairError):
            match_pair.build_pair(BASE, "/eval/x", "/eval/x")
        with self.assertRaises(match_pair.MatchPairError):
            match_pair.build_pair(BASE, " ", "/eval/after")
        no_eval = copy.deepcopy(BASE)
        del no_eval["engines"]["a"]["options"]["EvalDir"]
        with self.assertRaises(match_pair.MatchPairError):
            match_pair.build_pair(no_eval, "/eval/before", "/eval/after")

    # {
    #   "責務": {"test_cli_writes_and_refuses_overwrite": "CLI が 2 つの設定を書き、既存のファイルを上書きしないことを確かめる"},
    #   "処理": ["基の設定を一時フォルダに書く", "CLI で 2 つを書き、中身を確かめる", "同じ出力先への再実行を拒否する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"ファイル": "一時フォルダに入力と出力を書く"}
    # }
    def test_cli_writes_and_refuses_overwrite(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            base_path = root / "base.json"
            base_path.write_text(json.dumps(BASE), encoding="utf-8")
            out = root / "pair"
            argv = ["--base", str(base_path), "--before-eval-dir", "/eval/b",
                    "--after-eval-dir", "/eval/a", "--out-dir", str(out)]
            code, err = run_cli(argv)
            self.assertEqual(code, 0, err)
            after = json.loads((out / "after.json").read_text(encoding="utf-8"))
            self.assertEqual(after["engines"]["a"]["options"]["EvalDir"], "/eval/a")
            code, err = run_cli(argv)
            self.assertEqual(code, 2)
            self.assertIn("上書きしません", err)


if __name__ == "__main__":
    unittest.main()
