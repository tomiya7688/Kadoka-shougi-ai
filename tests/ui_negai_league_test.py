"""願いの大樹のループ API（画面サーバー経由）の結合テスト。

環境変数 NEGAI_LEAGUE_SERVICE に negai_league_service の実行ファイルを指定すると、
開始・進捗・停止・結果取得を実プロセスで確かめる（Issue #197）。
"""

import http.client
import importlib.util
import json
import os
import tempfile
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

    def test_integrated_page_is_served(self):
        # 統合の画面（D-58）の外枠と、組み込む部品・タブの script が配信できること
        for path in ("/integrated/index.html", "/integrated/app.js", "/integrated/style.css", "/negai_league/panel.js"):
            connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
            connection.request("GET", path)
            self.assertEqual(connection.getresponse().status, 200, path)
            connection.close()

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

    def wait_for(self, state):
        body = {}
        for _ in range(120):
            _, body = self.post({"cmd": "status"})
            if body["state"] == state:
                break
            time.sleep(0.5)
        self.assertEqual(body["state"], state)
        return body

    def test_default_n_and_data_source_are_recorded(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        small = {"rounds": 1, "max_plies": 16, "simulations": 2, "compare_pairs": 1, "opening_plies": 2}
        # N 未指定: 既定の 8（局数が 8 より少なければラウンド単位）。data_source の既定は own_games。
        status, body = self.post(dict(small, cmd="start", games=3))
        self.assertEqual(status, 200)
        self.assertEqual((body["learn_every_n_games"], body["data_source"]), (3, "own_games"))
        self.wait_for("done")
        status, body = self.post(dict(small, cmd="start", games=10))
        self.assertEqual(body["learn_every_n_games"], 8)
        self.wait_for("done")
        # 指定した N と data_source が、結果の各ラウンドに残る。
        self.post(dict(small, cmd="start", games=4, learn_every_n_games=2, data_source="auto"))
        self.wait_for("done")
        _, result = self.post({"cmd": "result"})
        record = result["result"]["rounds"][0]
        self.assertEqual((record["learn_every_n_games"], record["learn_events"], record["data_source"]), (2, 2, "auto"))
        # リーグの棋譜フォルダが無いので、auto は own_games に落ち、理由が残る（#323）。
        self.assertEqual(record["effective_sources"], ["own_games:league_pool_empty"])

    def test_league_games_dir_feeds_league_all(self):
        # リーグの棋譜フォルダを渡すと league_all がその棋譜を使い、無い時は own_games に落ちて理由が残る（#323）。
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        small = {"rounds": 1, "games": 2, "learn_every_n_games": 1, "max_plies": 16, "simulations": 2, "compare_pairs": 1, "opening_plies": 2}
        with tempfile.TemporaryDirectory() as folder:
            rows = [{"a_is_black": True, "result": "a_win", "moves": []}, {"a_is_black": False, "result": "b_win", "moves": []}, {"result": "unknown"}]
            Path(folder, "games.jsonl").write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
            status, body = self.post(dict(small, cmd="start", data_source="league_all", league_games_dir=folder))
            self.assertEqual(status, 200)
            self.assertEqual((body["league_pool_games"], body["league_skipped_rows"]), (2, 1))
            self.wait_for("done")
            _, result = self.post({"cmd": "result"})
            self.assertEqual(result["result"]["rounds"][0]["effective_sources"], ["league_all"])
            status, _ = self.post(dict(small, cmd="start", data_source="league_all", league_games_dir=str(Path(folder, "missing"))))
            self.assertEqual(status, 400)
        self.post(dict(small, cmd="start", data_source="league_all"))
        self.wait_for("done")
        _, result = self.post({"cmd": "result"})
        self.assertEqual(result["result"]["rounds"][0]["effective_sources"], ["own_games:league_pool_empty"])

    def test_out_of_range_values_return_400(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        for extra in ({"learn_every_n_games": 0}, {"learn_every_n_games": 9}, {"data_source": "everyone"}, {"mix_ratio": 2}):
            status, body = self.post(dict({"cmd": "start", "rounds": 1, "games": 8}, **extra))
            self.assertEqual(status, 400, extra)
            self.assertFalse(body["ok"])

    def test_trigger_starts_every_n_league_games(self):
        if not self.service:
            self.skipTest("NEGAI_LEAGUE_SERVICE is not set")
        job = {"cmd": "trigger", "every_games": 10, "rounds": 1, "games": 2, "max_plies": 16, "simulations": 2, "compare_pairs": 1}
        _, body = self.post(dict(job, league_games=5))
        self.assertFalse(body["started"])
        _, body = self.post(dict(job, league_games=10))
        self.assertTrue(body["started"])
        self.wait_for("done")
        _, body = self.post(dict(job, league_games=15))
        self.assertFalse(body["started"])
        _, body = self.post(dict(job, league_games=20))
        self.assertTrue(body["started"])
        self.wait_for("done")
        status, _ = self.post({"cmd": "trigger", "every_games": 0, "league_games": 1})
        self.assertEqual(status, 400)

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
