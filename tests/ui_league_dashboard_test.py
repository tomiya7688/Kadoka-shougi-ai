"""League Dashboard の画面ファイルと model.js の検査（標準ライブラリの unittest）。

実行: python3 -m unittest tests/ui_league_dashboard_test.py -v
Node が使えない環境では、JS の関数テストだけを飛ばします。
"""

import json
import shutil
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
DASH = REPO / "ui" / "league_dashboard"
JS_TEST = REPO / "tests" / "ui_league_dashboard_js_test.js"


class LeagueDashboardTest(unittest.TestCase):
    def test_files_exist_and_html_links_scripts(self):
        html = (DASH / "index.html").read_text(encoding="utf-8")
        for name in ("style.css", "model.js", "app.js"):
            self.assertTrue((DASH / name).is_file())
            self.assertIn(name, html)

    def test_sample_bundle_schema(self):
        data = json.loads((DASH / "sample_bundle.json").read_text(encoding="utf-8"))
        self.assertEqual(data["schema"], "kadoka.league_view.v1")
        self.assertGreaterEqual(len(data["participants"]), 2)

    def test_server_serves_dashboard(self):
        # 静的サーバーは ui/ 配下を配るので、画面の入口が解決できることを確認する
        import importlib.util

        spec = importlib.util.spec_from_file_location("serve", REPO / "tools" / "ui_server" / "serve.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        path = module.resolve_static_path(REPO / "ui", "/league_dashboard/index.html")
        self.assertIsNotNone(path)

    def test_app_wires_direct_match_hall_of_fame_and_regression(self):
        # 画面の操作が model.js の関数へ届くことを、app.js の配線で確認する（#323 の完了条件）
        app = (DASH / "app.js").read_text(encoding="utf-8")
        for needle in (
            "M.buildDirectMatchConfig(",
            'on("#direct-build"',
            "M.detectRegressions(",
            "regressionHtml(b, ai)",
            "id='bf-hof'",
            "hall_of_fame: bf.hof",
            "M.loadPreset(t)",
            'on("#export-preset"',
        ):
            self.assertIn(needle, app)

    @unittest.skipUnless(shutil.which("node"), "node が無い環境では JS テストを飛ばします（#323）")
    def test_model_js(self):
        result = subprocess.run(["node", str(JS_TEST)], capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
