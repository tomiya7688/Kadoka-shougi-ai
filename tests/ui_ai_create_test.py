"""AI作成画面（Issue #98）の配信・API・UI Analyzer 対象の検査（標準ライブラリの unittest）。

実行: KADOKA_AI_CREATE_CLI=<kadoka_ai_create のパス> python3 -m unittest ui_ai_create_test（tests/ で実行）
CLI が無い時は、CLI を使う検査を理由つきでスキップします。
"""

import http.client
import importlib.util
import json
import os
import re
import shutil
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
UI_DIR = REPO / "ui"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"
CLI = os.environ.get("KADOKA_AI_CREATE_CLI", "")
START = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
AFTER = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2"
CLOCK = '"clock":{"black_main_ms":60000,"white_main_ms":59000,"black_byoyomi_ms":30000,"white_byoyomi_ms":30000,"black_increment_ms":0,"white_increment_ms":0,"per_move_limit_ms":null}'
POST_HEADERS = {"Content-Type": "application/json", "X-Requested-By": "kadoka-ui"}


def load_serve_module():
    spec = importlib.util.spec_from_file_location("serve_ai", SERVER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def write_game(folder, number):
    # {
    #   "責務": { "write_game": "1 対局ぶんの BoardState と GameAux を書く" },
    #   "引数": { "folder": "書き込み先", "number": "対局の連番" },
    #   "戻り値": {}
    # }
    folder.mkdir(parents=True)
    game_id = str(number).rjust(26, "0")
    board = [
        '{"schema":"kadoka.board_state","version":1,"game_id":"%s","ply":0,"sfen":"%s","side_to_move":"black",%s}' % (game_id, START, CLOCK),
        '{"schema":"kadoka.board_state","version":1,"game_id":"%s","ply":1,"sfen":"%s","side_to_move":"white",%s}' % (game_id, AFTER, CLOCK),
    ]
    aux = [
        '{"schema":"kadoka.game_aux","version":1,"game_id":"%s","ply":0,"event_index":0,"event_type":"action","actor":"black","action":{"type":"move","move":"7g7f"},"result":{"status":"accepted","reason":null},"terminal":null}' % game_id,
        '{"schema":"kadoka.game_aux","version":1,"game_id":"%s","ply":1,"event_index":1,"event_type":"action","actor":"white","action":{"type":"resign"},"result":{"status":"accepted","reason":null},"terminal":null}' % game_id,
        '{"schema":"kadoka.game_aux","version":1,"game_id":"%s","ply":1,"event_index":2,"event_type":"terminal","actor":null,"action":null,"result":null,"terminal":{"result":"black_win","reason":"resignation"}}' % game_id,
    ]
    (folder / "board_state.jsonl").write_text("\n".join(board) + "\n", encoding="utf-8")
    (folder / "game_aux.jsonl").write_text("\n".join(aux) + "\n", encoding="utf-8")


class AnalyzerTargetTest(unittest.TestCase):
    # {
    #   "責務": { "AnalyzerTargetTest": "UI Analyzer の対象定義と画面の data-testid が一致することを確かめる" },
    #   "処理": ["analyzer_targets.json を読む", "必須の testid が HTML にあるか見る"],
    #   "副作用": [],
    #   "エラー": {}
    # }
    def test_ai_create_is_registered_and_testids_exist(self):
        targets = json.loads((UI_DIR / "analyzer_targets.json").read_text(encoding="utf-8"))
        self.assertEqual(targets["schema"], "kadoka.ui_analyzer_targets")
        screen = next(s for s in targets["screens"] if s["id"] == "ai_create")
        html = (UI_DIR / screen["path"].lstrip("/")).read_text(encoding="utf-8")
        found = set(re.findall(r'data-testid="([^"]+)"', html))
        self.assertEqual(sorted(set(screen["required_testids"]) - found), [])
        for operation in screen["primary_operations"]:
            self.assertIn(operation["trigger"], found)
            self.assertIn(operation["expect"], found)

    def test_js_unit_tests_pass(self):
        node = shutil.which("node")
        if node is None:
            self.skipTest("Node が無いため JavaScript の関数テストを実行しません")
        done = subprocess.run([node, str(REPO / "tests" / "ui_ai_create_js_test.js")], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)


class ApiTest(unittest.TestCase):
    # {
    #   "責務": { "ApiTest": "AI作成 API を実際の kadoka_ai_create につないで、基本フローを通しで確かめる" },
    #   "フィールド": { "tmp": "一時フォルダ", "server": "port 0 のテスト用サーバー", "port": "実際のポート" },
    #   "処理": ["学習データを作る", "サーバーを起動する", "info・browse・scan・jobs・models を呼ぶ"],
    #   "副作用": ["127.0.0.1 の空きポートと一時フォルダを使う"],
    #   "エラー": {}
    # }
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix="kadoka_ai_ui_"))
        write_game(cls.tmp / "data" / "game-001", 1)
        write_game(cls.tmp / "data" / "sub" / "game-002", 2)
        (cls.tmp / "empty").mkdir()
        serve = load_serve_module()
        cls.server = serve.make_server(UI_DIR, 0, CLI, cls.tmp / "store")
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=5)
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def call(self, method, path, body=None, headers=None, host=None):
        # {
        #   "責務": { "call": "API へ要求を送り、状態と JSON を返す" },
        #   "引数": { "method": "GET か POST", "path": "URL のパス", "body": "POST の辞書", "headers": "追加の見出し", "host": "Host の上書き" },
        #   "戻り値": { "result": "(状態コード, 辞書)" }
        # }
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        all_headers = dict(headers or {})
        if host:
            all_headers["Host"] = host
        data = json.dumps(body).encode("utf-8") if body is not None else None
        conn.request(method, path, body=data, headers=all_headers)
        response = conn.getresponse()
        payload = json.loads(response.read() or b"{}")
        conn.close()
        return response.status, payload

    def need_cli(self):
        if not CLI:
            self.skipTest("KADOKA_AI_CREATE_CLI が未設定のため、CLI を使う検査を実行しません")

    def test_screen_is_served(self):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=10)
        for path in ("/ai_create/index.html", "/ai_create/app.js", "/ai_create/style.css"):
            conn.request("GET", path)
            response = conn.getresponse()
            response.read()
            self.assertEqual(response.status, 200, path)
        conn.close()

    def test_post_without_header_and_bad_host_are_rejected(self):
        status, _ = self.call("POST", "/api/ai_create/scan", {"folder": "/x"}, {"Content-Type": "application/json"})
        self.assertEqual(status, 403)
        status, _ = self.call("GET", "/api/ai_create/info", host="evil.example")
        self.assertEqual(status, 403)
        status, _ = self.call("GET", "/api/ai_create/unknown")
        self.assertEqual(status, 404)

    def test_info_lists_presets_and_templates(self):
        self.need_cli()
        status, info = self.call("GET", "/api/ai_create/info")
        self.assertEqual(status, 200)
        self.assertEqual([p["id"] for p in info["presets"]], ["light", "standard"])
        self.assertTrue(next(p for p in info["presets"] if p["id"] == "standard")["recommended"])
        self.assertTrue(any(not t["available"] and "#302" in t["unavailable_reason"] for t in info["templates"]))

    def test_browse_lists_subfolders(self):
        status, listing = self.call("GET", "/api/ai_create/browse?path=" + str(self.tmp / "data"))
        self.assertEqual(status, 200)
        self.assertEqual(sorted(listing["entries"]), ["game-001", "sub"])
        status, _ = self.call("GET", "/api/ai_create/browse?path=" + str(self.tmp / "nothing"))
        self.assertEqual(status, 400)

    def test_scan_recognizes_core_format_and_reports_failure(self):
        self.need_cli()
        status, ok = self.call("POST", "/api/ai_create/scan", {"folder": str(self.tmp / "data")}, POST_HEADERS)
        self.assertEqual(status, 200)
        self.assertTrue(ok["scan"]["usable"])
        self.assertEqual((ok["scan"]["format"], ok["scan"]["games"]), ("kadoka_core", 2))
        status, bad = self.call("POST", "/api/ai_create/scan", {"folder": str(self.tmp / "empty")}, POST_HEADERS)
        self.assertFalse(bad["scan"]["usable"])
        self.assertTrue(bad["scan"]["errors"])
        status, _ = self.call("POST", "/api/ai_create/scan", {"folder": ""}, POST_HEADERS)
        self.assertEqual(status, 400)

    def wait_job(self, job_id):
        for _ in range(200):
            status, job = self.call("GET", "/api/ai_create/jobs/" + job_id)
            self.assertEqual(status, 200)
            if job["state"] != "running":
                return job
            time.sleep(0.1)
        self.fail("ジョブが終わりません")

    def test_basic_flow_creates_and_registers_model(self):
        self.need_cli()
        body = {"folder": str(self.tmp / "data"), "preset": "light", "template": "linear_move_scorer_v1"}
        status, started = self.call("POST", "/api/ai_create/jobs", body, POST_HEADERS)
        self.assertEqual(status, 202)
        job = self.wait_job(started["job_id"])
        self.assertEqual(job["state"], "succeeded", job)
        self.assertTrue(job["progress"] and job["progress"][-1]["percent"] == 100)
        self.assertTrue(job["result"]["match_hint"])
        status, models = self.call("GET", "/api/ai_create/models")
        self.assertIn(job["result"]["model_id"], [m["model_id"] for m in models["models"]])

    def test_failed_job_shows_reason(self):
        self.need_cli()
        body = {"folder": str(self.tmp / "empty"), "preset": "light", "template": "linear_move_scorer_v1"}
        _, started = self.call("POST", "/api/ai_create/jobs", body, POST_HEADERS)
        job = self.wait_job(started["job_id"])
        self.assertEqual(job["state"], "failed")
        self.assertTrue(job["error"])
        self.assertEqual(job["result"]["failed_stage"], "scan")
        body["template"] = "supervised_policy"
        body["folder"] = str(self.tmp / "data")
        _, started = self.call("POST", "/api/ai_create/jobs", body, POST_HEADERS)
        job = self.wait_job(started["job_id"])
        self.assertEqual(job["state"], "failed")
        self.assertIn("#302", job["error"])

    def test_job_request_validation(self):
        self.need_cli()
        status, _ = self.call("POST", "/api/ai_create/jobs", {"folder": "/x"}, POST_HEADERS)
        self.assertEqual(status, 400)
        status, _ = self.call("GET", "/api/ai_create/jobs/nope")
        self.assertEqual(status, 404)


if __name__ == "__main__":
    unittest.main()
