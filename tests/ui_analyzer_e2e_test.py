"""UI Analyzer の通し検査（ヘッドレス Chromium と Node の Playwright が必要）。

実行: python3 -m unittest tests/ui_analyzer_e2e_test.py -v
ブラウザの場所は環境変数 UI_ANALYZER_CHROMIUM、Playwright の場所は UI_ANALYZER_PLAYWRIGHT で指定できる（省略時は既定の場所）。
ブラウザが無い時は検査を飛ばさず失敗させる（CI で検査が消えないように）。
"""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
ANALYZER = REPO / "tools" / "ui_analyzer" / "analyze.py"
# 配布物の画面を検査する時は UI_ANALYZER_UI_ROOT で install 先を指定する（#103）。
UI_ROOT = Path(os.environ.get("UI_ANALYZER_UI_ROOT") or REPO / "ui")
FIXTURES = REPO / "tests" / "ui_analyzer" / "fixtures"
BROKEN_SCREENS = FIXTURES / "broken_screens.json"
# 不良フィクスチャで必ず失敗すること（回帰の検出）
EXPECTED_BROKEN_FAILS = {
    "display.controls_present",
    "control.enabled",
    "label.accessible_name",
    "layout.overflow_x",
    "layout.control_overlap",
    "error.region",
    "error.console",
    "contrast.body_text",
    "reach.tab",
    "operation.term_weight_change",
}


# {
#   "責務": { "run_analyzer": "analyze.py を別プロセスで動かし、終了コードと result.json を返す" },
#   "処理": ["画面の場所と出力先を引数にする", "環境変数を引き継ぐ", "出力の result.json を読む"],
#   "引数": { "out": "出力先", "ui_root": "配信する画面ディレクトリ", "screens": "画面定義の JSON" },
#   "戻り値": { "result": "(終了コード, result.json の dict)" },
#   "副作用": ["ブラウザとローカルサーバーを起動する", "出力先に結果を書く"],
#   "エラー": { "AssertionError": "result.json が無い時" }
# }
def run_analyzer(out, ui_root, screens):
    command = [
        sys.executable,
        str(ANALYZER),
        "--out",
        str(out),
        "--ui-root",
        str(ui_root),
        "--screens",
        str(screens),
    ]
    completed = subprocess.run(command, capture_output=True, encoding="utf-8", errors="replace", timeout=900)
    result_path = Path(out) / "result.json"
    if not result_path.exists():
        raise AssertionError("result.json がありません:\n" + completed.stdout + completed.stderr)
    return completed, json.loads(result_path.read_text(encoding="utf-8"))


class PresetScreenE2ETest(unittest.TestCase):
    # {
    #   "責務": { "PresetScreenE2ETest": "実際の αβ 探索プリセット画面が全ての必須検査に合格することを確かめる" },
    #   "処理": ["実際の ui/ を検査する", "終了コードが 0 であることを確かめる", "全サイズ・全必須検査が合格することを確かめる"],
    #   "副作用": ["一時ディレクトリに結果を書く"],
    #   "エラー": {}
    # }

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.completed, cls.report = run_analyzer(
            Path(cls.tmp.name) / "preset",
            UI_ROOT,
            ANALYZER.parent / "screens.json",
        )

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_exit_code_is_zero(self):
        self.assertEqual(self.completed.returncode, 0, self.completed.stdout + self.completed.stderr)

    def test_report_is_ok_and_schema_is_fixed(self):
        self.assertTrue(self.report["ok"])
        self.assertEqual(self.report["required_failures"], 0)
        self.assertEqual(self.report["schema"], "kadoka-ui-analyzer-report/1")

    def test_every_size_runs_every_required_check(self):
        screen = self.report["screens"][0]
        self.assertEqual(self.report["sizes"], ["desktop", "tablet", "mobile"])
        for size in self.report["sizes"]:
            ids = {c["id"] for c in screen["checks"] if c["size"] == size}
            for expected in ["display.controls_visible", "reach.tab", "contrast.body_text", "operation.term_weight_change", "failure.invalid_weight_recovers"]:
                self.assertIn(expected, ids, size)

    def test_screenshots_are_saved(self):
        screen = self.report["screens"][0]
        shots = [c for c in screen["checks"] if c["id"] == "screenshot"]
        self.assertEqual(len(shots), 3)
        self.assertTrue(all(c["result"] == "pass" for c in shots))

    # {
    #   "責務": { "test_preset_select_runs_and_passes": "Preset 選択画面の操作と失敗時の表示が全サイズで合格することを確かめる" },
    #   "処理": ["画面の検査結果を取り出す", "サイズごとに操作と失敗時の表示の合否を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": [],
    #   "エラー": { "AssertionError": "画面が無い、または不合格の時" }
    # }
    def test_preset_select_runs_and_passes(self):
        screen = next(s for s in self.report["screens"] if s["id"] == "preset_select")
        passed = {(c["size"], c["id"]) for c in screen["checks"] if c["result"] == "pass"}
        for size in self.report["sizes"]:
            self.assertIn((size, "operation.preset_choose"), passed)
            self.assertIn((size, "failure.invalid_name_recovers"), passed)

    def test_planned_screens_are_listed_as_not_covered(self):
        names = [p["name"] for p in self.report["planned_screens"]]
        self.assertIn("対局画面", names)
        self.assertIn("Model Hub 主要画面", names)


class BrokenFixtureE2ETest(unittest.TestCase):
    # {
    #   "責務": { "BrokenFixtureE2ETest": "意図的に不具合を入れた画面で、対応する検査が必ず失敗することを確かめる" },
    #   "処理": ["不良フィクスチャを検査する", "終了コードが 1 であることを確かめる", "想定した検査の失敗が全て出ることを確かめる"],
    #   "副作用": ["一時ディレクトリに結果を書く"],
    #   "エラー": {}
    # }

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.completed, cls.report = run_analyzer(
            Path(cls.tmp.name) / "broken",
            FIXTURES,
            BROKEN_SCREENS,
        )

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_exit_code_is_one(self):
        self.assertEqual(self.completed.returncode, 1, self.completed.stdout + self.completed.stderr)
        self.assertFalse(self.report["ok"])

    def test_every_expected_regression_fails(self):
        failed = {c["id"] for c in self.report["screens"][0]["checks"] if c["required"] and c["result"] == "fail"}
        self.assertLessEqual(EXPECTED_BROKEN_FAILS, failed)


class InvalidScreensTest(unittest.TestCase):
    # {
    #   "責務": { "InvalidScreensTest": "壊れた画面定義では実行せず、終了コード 2 で止まることを確かめる" },
    #   "処理": ["必須キーの無い定義を渡す", "終了コードが 2 であることを確かめる"],
    #   "副作用": ["一時ディレクトリに定義を書く"],
    #   "エラー": {}
    # }

    def test_invalid_definition_exits_with_two(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad = Path(tmp) / "bad.json"
            bad.write_text(json.dumps({"sizes": [{"name": "d", "width": 100, "height": 100}], "screens": [{"id": "x"}]}), encoding="utf-8")
            completed = subprocess.run(
                [sys.executable, str(ANALYZER), "--out", str(Path(tmp) / "out"), "--screens", str(bad)],
                capture_output=True,
                encoding="utf-8",
                errors="replace",
                timeout=120,
            )
            self.assertEqual(completed.returncode, 2, completed.stderr)


if __name__ == "__main__":
    unittest.main()
