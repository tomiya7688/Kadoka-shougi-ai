"""αβ探索プリセット画面と静的サーバーの検査（標準ライブラリの unittest）。

実行: python3 -m unittest tests/ui_alpha_beta_preset_test.py -v
Node が使える環境では、app.js の関数テスト（tests/ui_alpha_beta_preset_js_test.js）も実行します。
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
PRESET_DIR = UI_DIR / "alpha_beta_preset"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"
JS_TEST = REPO / "tests" / "ui_alpha_beta_preset_js_test.js"
# 画面に出す評価項目の ID（固定順）
TERM_IDS = ["material", "king_safety", "mobility", "piece_square", "pawn_advance", "hanging_piece"]


def load_serve_module():
    # tools/ui_server/serve.py は標準ライブラリだけで書かれているので、パスから直接読み込む
    spec = importlib.util.spec_from_file_location("serve", SERVER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StaticServerTest(unittest.TestCase):
    # {
    #   "責務": { "StaticServerTest": "静的サーバーが画面を配り、外のファイルを出さないことを確かめる" },
    #   "フィールド": { "server": "port 0 で起動したテスト用サーバー", "port": "実際に使われたポート" },
    #   "処理": ["port 0 で起動する", "別スレッドで待ち受ける", "各パスを要求して状態を確かめる", "終了時に止める"],
    #   "副作用": ["127.0.0.1 の空きポートを一時的に使う"],
    #   "エラー": {}
    # }
    @classmethod
    def setUpClass(cls):
        cls.serve = load_serve_module()
        cls.server = cls.serve.make_server(UI_DIR, 0)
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
    #   "処理": ["接続を開く", "パスをそのまま送る（正規化しない）", "状態と本文を受け取る"],
    #   "引数": { "path": "要求する URL のパス" },
    #   "戻り値": { "result": "(状態コード, 本文のバイト列)" },
    #   "副作用": ["ローカルの接続を1つ使う"],
    #   "エラー": {}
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
    #   "責務": { "test_index_html_is_served": "入口の HTML が 200 で返ることを確かめる" },
    #   "処理": ["index.html を要求する", "状態が 200 か見る", "HTML の文字列を含むか見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_index_html_is_served(self):
        status, body = self._get("/alpha_beta_preset/index.html")
        self.assertEqual(status, 200)
        self.assertIn("<h1>".encode("utf-8"), body)

    # {
    #   "責務": { "test_app_js_is_served": "app.js が 200 で返ることを確かめる" },
    #   "処理": ["app.js を要求する", "状態が 200 か見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_app_js_is_served(self):
        status, _ = self._get("/alpha_beta_preset/app.js")
        self.assertEqual(status, 200)

    # {
    #   "責務": { "test_style_css_is_served": "style.css が 200 で返ることを確かめる" },
    #   "処理": ["style.css を要求する", "状態が 200 か見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_style_css_is_served(self):
        status, _ = self._get("/alpha_beta_preset/style.css")
        self.assertEqual(status, 200)

    # {
    #   "責務": { "test_path_traversal_is_404": "root の外を指すパスが 404 になることを確かめる" },
    #   "処理": ["../ で外の serve.py を要求する", "%2e%2e を使った形も要求する", "どちらも 404 か見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_path_traversal_is_404(self):
        for path in [
            "/../tools/ui_server/serve.py",
            "/alpha_beta_preset/../../tools/ui_server/serve.py",
            "/%2e%2e/tools/ui_server/serve.py",
        ]:
            with self.subTest(path=path):
                status, _ = self._get(path)
                self.assertEqual(status, 404)

    # {
    #   "責務": { "test_missing_file_is_404": "存在しないファイルが 404 になることを確かめる" },
    #   "処理": ["存在しないパスを要求する", "404 か見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_missing_file_is_404(self):
        status, _ = self._get("/alpha_beta_preset/missing.js")
        self.assertEqual(status, 404)

    # {
    #   "責務": { "test_server_binds_loopback_only": "待ち受けが 127.0.0.1 に限られることを確かめる" },
    #   "処理": ["サーバーの待ち受けアドレスを見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_server_binds_loopback_only(self):
        self.assertEqual(self.server.server_address[0], "127.0.0.1")

    # {
    #   "責務": { "test_resolve_rejects_outside_paths": "解決関数が root の外を None にすることを確かめる" },
    #   "処理": ["root の外を指すパスを渡す", "None になるか見る", "内側のファイルは見つかるか見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_resolve_rejects_outside_paths(self):
        self.assertIsNone(self.serve.resolve_static_path(UI_DIR, "/../tools/ui_server/serve.py"))
        self.assertIsNone(self.serve.resolve_static_path(UI_DIR, "/alpha_beta_preset/\x00.js"))
        found = self.serve.resolve_static_path(UI_DIR, "/alpha_beta_preset/app.js?v=1")
        self.assertEqual(found, (PRESET_DIR / "app.js").resolve())


class PresetPageTest(unittest.TestCase):
    # {
    #   "責務": { "PresetPageTest": "入口の HTML に6つの評価項目が揃うことを確かめる" },
    #   "処理": ["index.html を読む", "各項目の ID を data-term で探す"],
    #   "副作用": [], "エラー": {}
    # }
    def setUp(self):
        self.html = (PRESET_DIR / "index.html").read_text(encoding="utf-8")

    # {
    #   "責務": { "test_all_six_terms_are_present": "6項目の ID と名前が HTML にあることを確かめる" },
    #   "処理": ["各 ID の data-term を探す", "各項目の日本語の名前を探す"],
    #   "副作用": [], "エラー": {}
    # }
    def test_all_six_terms_are_present(self):
        labels = ["駒の価値", "玉の安全", "機動力", "駒の位置", "歩の前進", "取られそうな駒"]
        for term_id, label in zip(TERM_IDS, labels):
            with self.subTest(term=term_id):
                self.assertIn('data-term="%s"' % term_id, self.html)
                self.assertIn(label, self.html)

    # {
    #   "責務": { "test_default_selection_is_material_and_king_safety": "既定で material と king_safety だけが選ばれていることを確かめる" },
    #   "処理": ["checked の付いた項目を集める", "2項目だけか見る"],
    #   "副作用": [], "エラー": {}
    # }
    def test_default_selection_is_material_and_king_safety(self):
        checked = [
            term_id
            for term_id in TERM_IDS
            if '<input type="checkbox" data-term="%s" id="term-%s" checked' % (term_id, term_id) in self.html
        ]
        self.assertEqual(checked, ["material", "king_safety"])


class NodeScriptTest(unittest.TestCase):
    # {
    #   "責務": { "NodeScriptTest": "Node があれば app.js の関数テストを実行する" },
    #   "処理": ["node --version が成功するか見る", "成功した時だけ JS テストを実行する", "無ければ skip と明記する"],
    #   "副作用": ["node プロセスを1つ起動する"], "エラー": {}
    # }
    def test_app_js_functions_with_node(self):
        node = shutil.which("node")
        if node is None:
            self.skipTest("Node が無いため app.js の関数テストはスキップします")
        version = subprocess.run([node, "--version"], capture_output=True, text=True, timeout=30)
        if version.returncode != 0:
            self.skipTest("node --version が失敗したため app.js の関数テストはスキップします")
        result = subprocess.run(
            [node, str(JS_TEST)], capture_output=True, text=True, timeout=120, cwd=str(REPO)
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
