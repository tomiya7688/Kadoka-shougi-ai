"""リーグ GUI / Ranking Dashboard の配信と、サンプル契約 JSON の検査（Issue #323）。

実行: python3 -m unittest tests/ui_league_dashboard_test.py -v
画面の配信を静的サーバーで確かめ、Node が使える環境では league_model.js の計算検査
（ui_league_dashboard_js_test.js）を実行します。
"""

import http.client
import importlib.util
import json
import shutil
import subprocess
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
UI_DIR = REPO / "ui"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"
DASHBOARD_DIR = UI_DIR / "league_dashboard"
JS_TEST = REPO / "tests" / "ui_league_dashboard_js_test.js"


class LeagueDashboardUiTest(unittest.TestCase):
    # {
    #   "責務": { "LeagueDashboardUiTest": "リーグ画面が静的サーバーで配られ、サンプル JSON が契約を満たすことを確かめる" },
    #   "副作用": ["127.0.0.1 の空きポートを一時的に使う"], "エラー": {}
    # }
    @classmethod
    def setUpClass(cls):
        spec = importlib.util.spec_from_file_location("serve", SERVER_PATH)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        cls.server = module.make_server(UI_DIR, 0)
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=5)

    # {
    #   "責務": { "_get": "指定パスへ GET を送り、状態と本文を返す" },
    #   "引数": { "path": "URL のパス" },
    #   "戻り値": { "result": "(状態コード, 本文)" },
    #   "副作用": ["ローカル接続を1つ使う"], "エラー": {}
    # }
    def _get(self, path):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        try:
            conn.request("GET", path)
            response = conn.getresponse()
            return response.status, response.read()
        finally:
            conn.close()

    # {
    #   "責務": { "test_files_are_served": "入口の HTML・計算用の JS・画面の JS・サンプル JSON が 200 で返ることを確かめる" },
    #   "副作用": [], "エラー": {}
    # }
    def test_files_are_served(self):
        for name in ["index.html", "league_model.js", "app.js", "sample_league_view.json"]:
            status, _ = self._get("/league_dashboard/" + name)
            self.assertEqual(status, 200, name)

    # {
    #   "責務": { "test_index_has_required_controls": "順位表・相性表・絞り込みの要素が HTML にあることを確かめる" },
    #   "副作用": [], "エラー": {}
    # }
    def test_index_has_required_controls(self):
        _, body = self._get("/league_dashboard/index.html")
        text = body.decode("utf-8")
        for marker in ["ranking-body", "matrix-mode", "kind-filter", "min-games", "json-input", "league_model.js"]:
            self.assertIn(marker, text)

    # {
    #   "責務": { "test_sample_is_valid_contract": "サンプル契約 JSON の schema と参加者数・対局数を確かめる" },
    #   "副作用": [], "エラー": {}
    # }
    def test_sample_is_valid_contract(self):
        view = json.loads((DASHBOARD_DIR / "sample_league_view.json").read_text(encoding="utf-8"))
        self.assertEqual(view["schema"], "kadoka.league_view")
        self.assertEqual(view["schema_version"], 1)
        self.assertGreaterEqual(len(view["participants"]), 2)
        self.assertGreaterEqual(len(view["games"]), 1)

    # {
    #   "責務": { "test_model_with_node": "Node で league_model.js と app.js の計算・表示補助を検査する" },
    #   "副作用": ["node プロセスを1つ起動する"], "エラー": {}
    # }
    def test_model_with_node(self):
        node = shutil.which("node")
        if node is None:
            self.skipTest("node が見つからないため league_model.js の関数テストはスキップします")
        result = subprocess.run([node, str(JS_TEST)], capture_output=True, text=True, timeout=120, cwd=str(REPO))
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)


if __name__ == "__main__":
    unittest.main()
