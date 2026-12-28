"""Preset 選択画面の検査（標準ライブラリの unittest）。

実行: python3 -m unittest tests/ui_preset_select_test.py -v
画面の配信と、Node が使える環境では app.js の契約 JSON 生成の検査（ui_preset_select_js_test.js）を行います。
"""

import http.client
import importlib.util
import shutil
import subprocess
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
UI_DIR = REPO / "ui"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"
JS_TEST = REPO / "tests" / "ui_preset_select_js_test.js"


class PresetSelectUiTest(unittest.TestCase):
    # {
    #   "責務": { "PresetSelectUiTest": "Preset 選択画面が静的サーバーで配られ、契約 JSON の生成が正しいことを確かめる" },
    #   "副作用": ["127.0.0.1 の空きポートを一時的に使う", "node プロセスを起動する"],
    #   "エラー": {}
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
    #   "責務": { "test_files_are_served": "入口の HTML と app.js が 200 で返ることを確かめる" },
    #   "副作用": [], "エラー": {}
    # }
    def test_files_are_served(self):
        for path in ("/preset_select/index.html", "/preset_select/app.js"):
            status, body = self._get(path)
            self.assertEqual(status, 200, path)
            self.assertTrue(body)

    # {
    #   "責務": { "test_app_js_with_node": "Node で契約 JSON の生成と拒否を検査する" },
    #   "副作用": ["node プロセスを1つ起動する"], "エラー": {}
    # }
    def test_app_js_with_node(self):
        node = shutil.which("node")
        if node is None:
            self.skipTest("node が見つからないため app.js の関数テストはスキップします")
        result = subprocess.run([node, str(JS_TEST)], capture_output=True, text=True, timeout=120, cwd=str(REPO))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
