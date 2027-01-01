"""学習・評価画面（Issue #99）の検査。実行: python3 -m unittest tests/ui_training_eval_test.py -v"""

import http.client
import importlib.util
import shutil
import subprocess
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
UI_DIR = REPO / "ui"
PAGE_DIR = UI_DIR / "training_eval"
JS_TEST = REPO / "tests" / "ui_training_eval_js_test.js"
# UI Analyzer が探す主要な data-testid
TEST_IDS = [
    "model-a", "model-b", "games", "seed", "move-seconds", "total-seconds",
    "emit-board-state", "emit-game-aux", "start-button", "stop-button",
    "progress-bar", "result-summary", "output-dir", "job-state", "dataset-link",
]


# {
#   "責務": { "load_serve_module": "配信サーバーを読み込む" },
#   "処理": ["パスから直接読む"], "引数": {}, "戻り値": { "module": "serve モジュール" },
#   "副作用": [], "エラー": {}
# }
def load_serve_module():
    spec = importlib.util.spec_from_file_location("serve", REPO / "tools" / "ui_server" / "serve.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# {
#   "責務": { "TrainingEvalPageTest": "画面が配信され、主要な部品が揃うことを確かめる" },
#   "フィールド": { "server": "port 0 のテスト用サーバー" },
#   "処理": ["サーバーを起動する", "HTML と testid を見る"],
#   "副作用": ["127.0.0.1 の空きポートを使う"], "エラー": {}
# }
class TrainingEvalPageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = load_serve_module().make_server(UI_DIR, 0)
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=5)

    # {
    #   "責務": { "test_page_assets_are_served": "入口・JS・CSS が 200 で返ることを確かめる" },
    #   "処理": ["3つのパスを要求する"], "副作用": [], "エラー": {}
    # }
    def test_page_assets_are_served(self):
        for name in ["index.html", "app.js", "style.css"]:
            conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
            conn.request("GET", "/training_eval/" + name)
            self.assertEqual(conn.getresponse().status, 200, name)
            conn.close()

    # {
    #   "責務": { "test_required_testids_exist": "UI Analyzer 対象の data-testid が HTML にあることを確かめる" },
    #   "処理": ["各 testid を探す"], "副作用": [], "エラー": {}
    # }
    def test_required_testids_exist(self):
        html = (PAGE_DIR / "index.html").read_text(encoding="utf-8")
        for test_id in TEST_IDS:
            with self.subTest(test_id=test_id):
                self.assertIn('data-testid="%s"' % test_id, html)

    # {
    #   "責務": { "test_all_inputs_have_labels": "入力欄にラベルがあることを確かめる" },
    #   "処理": ["各 id の for を探す"], "副作用": [], "エラー": {}
    # }
    def test_all_inputs_have_labels(self):
        html = (PAGE_DIR / "index.html").read_text(encoding="utf-8")
        for field in ["mode", "model-a", "model-b", "games", "seed", "move-seconds", "total-seconds"]:
            self.assertIn('for="%s"' % field, html)


# {
#   "責務": { "NodeScriptTest": "Node があれば app.js の関数テストを実行する" },
#   "処理": ["node を探す", "無ければ skip する", "実行して終了コードを見る"],
#   "副作用": ["node プロセスを起動する"], "エラー": {}
# }
class NodeScriptTest(unittest.TestCase):
    def test_app_js_functions_with_node(self):
        node = shutil.which("node")
        if node is None:
            self.skipTest("Node が無いため関数テストはスキップします")
        result = subprocess.run([node, str(JS_TEST)], capture_output=True, text=True, timeout=120, cwd=str(REPO))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
