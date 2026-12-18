"""願いの大樹のループ API（画面サーバー経由）の結合テスト。

環境変数 NEGAI_LEAGUE_SERVICE に negai_league_service の実行ファイルを指定すると、
開始・進捗・停止・結果取得を実プロセスで確かめる（Issue #197）。
"""

import http.client
import importlib.util
import json
import os
import threading
import time
import unittest
from pathlib import Path

SERVER_PATH = Path(__file__).resolve().parents[1] / "tools" / "ui_server" / "serve.py"
UI_ROOT = Path(__file__).resolve().parents[1] / "ui"


def load_serve():
    spec = importlib.util.spec_from_file_location("serve", SERVER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# {
#   "責務": { "NegaiApiTest": "/api/negai の命令の検査と、実プロセスでの開始・停止・結果取得を確かめる" },
#   "処理": ["サーバーを空きポートで起動する", "命令を POST する", "終了時に橋を閉じる"],
#   "副作用": ["ローカルのソケットと子プロセスを使う"],
#   "エラー": { "skip": "NEGAI_LEAGUE_SERVICE が無い時は実プロセスのテストを飛ばす" }
# }
class NegaiApiTest(unittest.TestCase):
    def setUp(self):
        self.serve = load_serve()
        self.service = os.environ.get("NEGAI_LEAGUE_SERVICE")
        self.server = self.serve.make_server(UI_ROOT, 0, self.service)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.port = self.server.server_address[1]

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        if self.server.negai_bridge is not None:
            self.server.negai_bridge.close()

    def post(self, payload):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=30)
        connection.request("POST", "/api/negai", body=json.dumps(payload), headers={"Content-Type": "application/json"})
        response = connection.getresponse()
        body = json.loads(response.read())
        connection.close()
        return response.status, body

    def test_page_is_served(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        connection.request("GET", "/negai_league/index.html")
        self.assertEqual(connection.getresponse().status, 200)

    def test_rejects_unknown_command(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        status, body = self.post({"cmd": "rm"})
        self.assertEqual(status, 400)
        self.assertFalse(body["ok"])
        status, _ = self.post({"cmd": "start", "rounds": "x"})
        self.assertEqual(status, 400)

    def test_start_progress_result(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        status, body = self.post({"cmd": "start", "rounds": 2, "games": 2, "max_plies": 24, "simulations": 4, "compare_pairs": 2, "opening_plies": 2})
        self.assertEqual((status, body["state"]), (200, "running"))
        for _ in range(60):
            _, body = self.post({"cmd": "status"})
            if body["state"] == "done":
                break
            time.sleep(0.5)
        self.assertEqual(body["state"], "done")
        self.assertEqual(body["rounds_done"], 2)
        _, result = self.post({"cmd": "result"})
        self.assertEqual(len(result["result"]["rounds"]), 2)

    def test_stop(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        self.post({"cmd": "start", "rounds": 50, "games": 200, "max_plies": 256, "simulations": 16})
        _, body = self.post({"cmd": "stop"})
        self.assertIn(body["state"], ("stopping", "stopped"))
        for _ in range(60):
            _, body = self.post({"cmd": "status"})
            if body["state"] == "stopped":
                break
            time.sleep(0.5)
        self.assertEqual(body["state"], "stopped")


if __name__ == "__main__":
    unittest.main()
