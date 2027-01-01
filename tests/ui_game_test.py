"""対局画面（ui/game/）と、対局の中継 API（POST /api/game）の検査。

実行: KADOKA_GAME_UI_BRIDGE=<kadoka_game_ui_bridge のパス> python3 -m unittest tests/ui_game_test.py -v
ctest（kadoka_game_ui_test）からは、KADOKA_GAME_UI_BRIDGE が自動で設定される。
KADOKA_GAME_UI_CHROME を設定すると、Chrome の headless で画面を開き、描画と操作の初期状態を確かめる。
"""

import http.client
import importlib.util
import json
import os
import shutil
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
UI_DIR = REPO / "ui"
GAME_DIR = UI_DIR / "game"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"

# 画面の検査で必要な data-testid（index.html に無ければ失敗する）
REQUIRED_TESTIDS = [
    "game-screen", "message", "hand-white", "hand-black", "turn", "clock-black", "clock-white",
    "result", "new-game", "resign", "move-list", "promotion-dialog", "promote-yes", "promote-no",
    "promote-cancel",
]


def load_serve_module():
    # tools/ui_server/serve.py は標準ライブラリだけで書かれているので、パスから直接読み込む
    spec = importlib.util.spec_from_file_location("serve", SERVER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def bridge_path():
    # 対局プロセスの実行ファイル。無ければ検査できないので、失敗させる
    value = os.environ.get("KADOKA_GAME_UI_BRIDGE", "")
    if not value or not Path(value).is_file():
        raise RuntimeError("KADOKA_GAME_UI_BRIDGE に kadoka_game_ui_bridge の実行ファイルを指定してください")
    return value


class GameApiTest(unittest.TestCase):
    # {
    #   "責務": { "GameApiTest": "対局 API と静的な画面の応答を、実際の画面サーバーで検査する" },
    #   "フィールド": { "server": "テスト用の画面サーバー（対局プロセスを中継する）", "port": "待ち受けポート" },
    #   "処理": ["テストごとに画面サーバーを 127.0.0.1 の空きポートで起動する", "終了時にサーバーと対局プロセスを止める"],
    #   "副作用": ["対局プロセスを起動する", "スレッドを起動する"],
    #   "補足": ["テストは独立させるため、テストごとに新しい対局を始める"]
    # }

    def setUp(self):
        serve = load_serve_module()
        self.server = serve.make_server(str(UI_DIR), 0, [bridge_path()])
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.server.game_bridge.close()
        self.thread.join(timeout=5)

    # {
    #   "責務": { "request": "画面サーバーへ HTTP の要求を1つ送り、応答の状態と本文を返す" },
    #   "処理": ["接続を作る", "要求を送る", "応答の状態と本文を読む"],
    #   "引数": {
    #     "method": "GET か POST",
    #     "path": "要求のパス",
    #     "body": "送る本文（文字列。省略可）"
    #   },
    #   "戻り値": { "status": "HTTP ステータス", "body": "応答の本文（文字列）" },
    #   "副作用": ["ソケットを開いて閉じる"],
    #   "エラー": {}
    # }
    def request(self, method, path, body=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        headers = {"Content-Type": "application/json"}
        conn.request(method, path, body=body, headers=headers)
        response = conn.getresponse()
        text = response.read().decode("utf-8")
        conn.close()
        return response.status, text

    # {
    #   "責務": { "api": "対局 API に JSON の要求を送り、応答を辞書で返す" },
    #   "処理": ["要求を JSON にして POST する", "200 であることを確かめる", "応答を辞書にして返す"],
    #   "引数": { "payload": "op と項目を持つ辞書" },
    #   "戻り値": { "response": "応答の辞書" },
    #   "副作用": ["対局プロセスへ要求を送る"],
    #   "エラー": { "AssertionError": "200 以外の応答" }
    # }
    def api(self, payload):
        status, text = self.request("POST", "/api/game", json.dumps(payload))
        self.assertEqual(status, 200, text)
        return json.loads(text)

    def test_index_html_has_required_testids(self):
        status, text = self.request("GET", "/game/index.html")
        self.assertEqual(status, 200)
        for testid in REQUIRED_TESTIDS:
            self.assertIn('data-testid="%s"' % testid, text)

    def test_game_scripts_are_served(self):
        for name in ["game_logic.js", "app.js", "style.css"]:
            status, _ = self.request("GET", "/game/" + name)
            self.assertEqual(status, 200, name)

    def test_new_game_state_is_start_position(self):
        response = self.api({"op": "new_game"})
        self.assertTrue(response["ok"])
        self.assertEqual(response["state"]["side_to_move"], "black")
        self.assertIsNone(response["state"]["result"])
        self.assertEqual(len(response["state"]["board"]), 81)
        self.assertIn("7g7f", response["state"]["legal_moves"])

    def test_one_game_to_resignation(self):
        # 開始→複数手→投了までを、API だけで1局完了させる
        self.api({"op": "new_game"})
        for usi in ["7g7f", "3c3d", "2g2f"]:
            response = self.api({"op": "move", "usi": usi})
            self.assertTrue(response["accepted"], usi)
        self.assertEqual(response["state"]["moves"], ["7g7f", "3c3d", "2g2f"])
        response = self.api({"op": "resign"})
        self.assertTrue(response["accepted"])
        # 投了したのは手番の後手なので、勝者は先手
        self.assertEqual(response["state"]["result"], {"reason": "resignation", "winner": "black"})
        after = self.api({"op": "move", "usi": "8c8d"})
        self.assertEqual(after["reason"], "game_over")

    def test_illegal_move_keeps_board_and_turn(self):
        # 違法手は拒否され、盤面と手番が変わらない（#87 の再操作の前提）
        self.api({"op": "new_game"})
        before = self.api({"op": "state"})["state"]
        response = self.api({"op": "move", "usi": "5e5a"})
        self.assertTrue(response["ok"])
        self.assertFalse(response["accepted"])
        self.assertEqual(response["reason"], "illegal_move")
        self.assertEqual(response["state"]["board"], before["board"])
        self.assertEqual(response["state"]["side_to_move"], "black")
        # 同じ局面から、正しい手で指し直せる
        self.assertTrue(self.api({"op": "move", "usi": "7g7f"})["accepted"])

    def test_bad_bodies_are_rejected(self):
        status, text = self.request("POST", "/api/game", "{not json")
        self.assertEqual(status, 400)
        self.assertIn("invalid_json", text)
        status, _ = self.request("POST", "/api/game", "[1,2]")
        self.assertEqual(status, 400)

    def test_other_methods_and_paths_are_405(self):
        # GET は静的なファイルとして探すので、対局 API のパスは存在しない（404）
        status, _ = self.request("GET", "/api/game")
        self.assertEqual(status, 404)
        status, _ = self.request("POST", "/other", "{}")
        self.assertEqual(status, 405)

    def test_oversized_body_is_413(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        conn.putrequest("POST", "/api/game")
        conn.putheader("Content-Length", str(10 * 1024 * 1024))
        conn.endheaders()
        response = conn.getresponse()
        response.read()
        conn.close()
        self.assertEqual(response.status, 413)

    def test_multiline_body_is_relayed_as_one_line(self):
        # 中継は 1 行 1 要求。改行を含む本文でも、応答は 1 行の JSON になる
        status, text = self.request("POST", "/api/game", '{\n"op":\n"state"\n}')
        self.assertEqual(status, 200)
        self.assertEqual(text.count("\n"), 0)
        self.assertTrue(json.loads(text)["ok"])


class GameApiWithoutBridgeTest(unittest.TestCase):
    # {
    #   "責務": { "GameApiWithoutBridgeTest": "対局プロセスが設定されていない時、対局 API が 503 を返すことを確かめる" },
    #   "処理": ["対局プロセス無しで画面サーバーを起動する", "POST /api/game が 503 を返すことを確かめる"],
    #   "副作用": ["スレッドを起動する"],
    #   "補足": ["画面（GET）は対局プロセス無しでも配る"]
    # }

    def test_api_is_503_without_bridge(self):
        serve = load_serve_module()
        server = serve.make_server(str(UI_DIR), 0, None)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            port = server.server_address[1]
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
            conn.request("POST", "/api/game", body='{"op":"state"}')
            response = conn.getresponse()
            text = response.read().decode("utf-8")
            conn.close()
            self.assertEqual(response.status, 503)
            self.assertIn("bridge_not_configured", text)
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
            conn.request("GET", "/game/index.html")
            self.assertEqual(conn.getresponse().status, 200)
            conn.close()
        finally:
            server.shutdown()
            server.server_close()
            thread.join(timeout=5)


class ChromeRenderTest(unittest.TestCase):
    # {
    #   "責務": { "ChromeRenderTest": "Chrome の headless で画面を開き、描画と初期表示を確かめる" },
    #   "処理": ["KADOKA_GAME_UI_CHROME が無ければ、この検査は実行しない", "画面サーバーを起動し、Chrome で DOM を出力する", "盤の升・手番・時計の表示を確かめる"],
    #   "副作用": ["Chrome と画面サーバーを起動する"],
    #   "エラー": { "RuntimeError": "対局プロセスの指定が無い" },
    #   "補足": ["クリック操作は、この検査の対象外（UI Analyzer の対象）"]
    # }

    def test_initial_render_in_chrome(self):
        chrome = os.environ.get("KADOKA_GAME_UI_CHROME", "")
        if not chrome or not shutil.which(chrome):
            self.skipTest("KADOKA_GAME_UI_CHROME が無いので、Chrome の描画検査は行いません")
        serve = load_serve_module()
        server = serve.make_server(str(UI_DIR), 0, [bridge_path()])
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        profile = tempfile.mkdtemp(prefix="kadoka-game-ui-")
        try:
            url = "http://127.0.0.1:%d/game/index.html" % server.server_address[1]
            completed = subprocess.run(
                [
                    chrome, "--headless=new", "--no-sandbox", "--disable-gpu",
                    "--user-data-dir=" + profile, "--virtual-time-budget=3000", "--dump-dom", url,
                ],
                capture_output=True, text=True, timeout=120,
            )
            dom = completed.stdout
            self.assertIn('data-testid="cell-7g"', dom)
            self.assertIn('data-testid="cell-5i"', dom)
            self.assertIn("手番: 先手", dom)
            self.assertNotIn("読み込み中", dom)
        finally:
            server.shutdown()
            server.server_close()
            server.game_bridge.close()
            thread.join(timeout=5)
            shutil.rmtree(profile, ignore_errors=True)


if __name__ == "__main__":
    unittest.main()
