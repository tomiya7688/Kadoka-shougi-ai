"""League 順位・相性ダッシュボードの検査（標準ライブラリの unittest）。

実行: python3 -m unittest tests/league_dashboard_test.py -v
対局結果ストアの読み込み、集計、CLI、画面の配信を確かめます。実際の対局や Rating は使いません。
"""

import contextlib
import http.client
import importlib.util
import io
import json
import shutil
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
VIEW_PATH = REPO / "tools" / "league_dashboard" / "league_view.py"
SERVER_PATH = REPO / "tools" / "ui_server" / "serve.py"
UI_DIR = REPO / "ui"
JS_TEST = REPO / "tests" / "league_dashboard_js_test.js"
# 対局結果ストア v1 の record_reference に使える ULID（仕様の例と同じ形）
ULID = "01ARZ3NDEKTSV4RRFFQ69G5FAV"


# {
#   "責務": {"load_view_module": "tools/league_dashboard/league_view.py を、パスから直接読み込む"},
#   "処理": ["ファイルパスからモジュールの仕様を作る", "モジュールを実行して返す"],
#   "戻り値": {"module": "読み込んだ league_view モジュール"},
#   "副作用": [],
#   "エラー": {}
# }
def load_view_module():
    # tools/league_dashboard/league_view.py は標準ライブラリだけで書かれているので、パスから直接読み込む
    spec = importlib.util.spec_from_file_location("league_view", VIEW_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


lv = load_view_module()


# {
#   "責務": {"make_record": "検査を通る対局レコードを作る（テスト用）"},
#   "引数": {"match_id": "対局 ID", "sente": "先手の参加者", "gote": "後手の参加者", "result": "結果", "main_ms": "持ち時間", "extra": "秒読みまたは一手時間の項目（辞書）"},
#   "戻り値": {"record": "対局レコードの辞書"},
#   "副作用": [],
#   "エラー": {}
# }
def make_record(match_id, sente, gote, result, main_ms=60000, extra=None):
    return {
        "match_id": match_id,
        "sente": sente,
        "gote": gote,
        "time_config": {"main_ms": main_ms, **(extra or {"byoyomi_ms": 5000})},
        "result": result,
        "record_reference": ULID,
    }


class ValidateRecordTest(unittest.TestCase):
    # {
    #   "責務": {"ValidateRecordTest": "対局レコードの検査が規則違反を拒否し、正常な形を通すことを確かめる"},
    #   "副作用": [],
    #   "エラー": {}
    # }

    def test_accepts_valid_record(self):
        record = make_record("m1", "a", "b", "win_sente")
        self.assertIs(lv.validate_match_record(record), record)

    def test_rejects_same_players(self):
        with self.assertRaises(lv.LeagueViewError):
            lv.validate_match_record(make_record("m1", "a", "a", "draw"))

    def test_rejects_unknown_result(self):
        with self.assertRaises(lv.LeagueViewError):
            lv.validate_match_record(make_record("m1", "a", "b", "win"))

    def test_rejects_bool_as_time(self):
        with self.assertRaises(lv.LeagueViewError):
            lv.validate_match_record(make_record("m1", "a", "b", "draw", main_ms=True))

    def test_rejects_both_extra_time_keys(self):
        record = make_record("m1", "a", "b", "draw", extra={"byoyomi_ms": 1, "per_move_ms": 2})
        with self.assertRaises(lv.LeagueViewError):
            lv.validate_match_record(record)

    def test_rejects_bad_reference(self):
        record = make_record("m1", "a", "b", "draw")
        record["record_reference"] = "not-ulid"
        with self.assertRaises(lv.LeagueViewError):
            lv.validate_match_record(record)


class BuildViewTest(unittest.TestCase):
    # {
    #   "責務": {"BuildViewTest": "参加者の組・持ち時間ごとの集計が正しいことを確かめる"},
    #   "副作用": [],
    #   "エラー": {}
    # }

    def setUp(self):
        self.records = [
            make_record("m1", "a", "b", "win_sente"),  # a の勝ち（a が先手）
            make_record("m2", "b", "a", "win_sente"),  # b の勝ち（b が先手）
            make_record("m3", "a", "b", "draw"),
            make_record("m4", "b", "a", "win_gote"),  # a の勝ち（a が後手）
            make_record("m5", "a", "b", "incomplete"),
            make_record("m6", "a", "c", "win_gote", main_ms=1000, extra={"per_move_ms": 500}),
        ]

    def test_pair_counts(self):
        view = lv.build_view(self.records)
        self.assertEqual(view["game_count"], 5)
        self.assertEqual(view["incomplete_count"], 1)
        self.assertEqual(view["participants"], ["a", "b", "c"])
        pair_ab = [p for p in view["pairs"] if (p["a"], p["b"]) == ("a", "b") and p["time"] == "byoyomi_ms=5000,main_ms=60000"][0]
        self.assertEqual(pair_ab["games"], 4)
        self.assertEqual(pair_ab["a_wins"], 2)
        self.assertEqual(pair_ab["b_wins"], 1)
        self.assertEqual(pair_ab["draws"], 1)
        self.assertEqual(pair_ab["a_sente_games"], 2)

    def test_time_controls_are_separate(self):
        view = lv.build_view(self.records)
        self.assertEqual(view["time_controls"], ["byoyomi_ms=5000,main_ms=60000", "main_ms=1000,per_move_ms=500"])

    def test_view_has_schema(self):
        view = lv.build_view(self.records)
        self.assertEqual(view["schema"], "kadoka.league_dashboard")
        self.assertEqual(view["schema_version"], 1)


class LoadAndCliTest(unittest.TestCase):
    # {
    #   "責務": {"LoadAndCliTest": "JSON Lines の読み込みと CLI の終了コードを確かめる"},
    #   "副作用": ["一時ディレクトリを作る"],
    #   "エラー": {}
    # }

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="league_dashboard_test_"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def write_lines(self, name, lines):
        path = self.tmp / name
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return path

    def test_load_reads_jsonl(self):
        good = json.dumps(make_record("m1", "a", "b", "draw"))
        path = self.write_lines("ok.jsonl", [good])
        self.assertEqual(len(lv.load_match_records(path)), 1)

    def test_load_rejects_duplicate_match_id(self):
        line = json.dumps(make_record("m1", "a", "b", "draw"))
        path = self.write_lines("dup.jsonl", [line, line])
        with self.assertRaisesRegex(lv.LeagueViewError, "重複"):
            lv.load_match_records(path)

    def test_load_rejects_broken_json_with_line_number(self):
        path = self.write_lines("bad.jsonl", [json.dumps(make_record("m1", "a", "b", "draw")), "{oops"])
        with self.assertRaisesRegex(lv.LeagueViewError, "2 行目"):
            lv.load_match_records(path)

    def test_load_rejects_blank_line(self):
        path = self.write_lines("blank.jsonl", [json.dumps(make_record("m1", "a", "b", "draw")), ""])
        with self.assertRaisesRegex(lv.LeagueViewError, "空行"):
            lv.load_match_records(path)

    def test_cli_writes_view(self):
        src = self.write_lines("in.jsonl", [json.dumps(make_record("m1", "a", "b", "win_sente"))])
        out = self.tmp / "view.json"
        with contextlib.redirect_stdout(io.StringIO()):
            status = lv.main(["--matches", str(src), "--out", str(out)])
        self.assertEqual(status, 0)
        self.assertEqual(json.loads(out.read_text(encoding="utf-8"))["game_count"], 1)

    def test_cli_returns_one_on_error(self):
        src = self.write_lines("bad.jsonl", ["{oops"])
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            status = lv.main(["--matches", str(src)])
        self.assertEqual(status, 1)
        self.assertIn("エラー", err.getvalue())


class UiServeTest(unittest.TestCase):
    # {
    #   "責務": {"UiServeTest": "League 画面が静的サーバーで配られることを確かめる"},
    #   "副作用": ["127.0.0.1 の空きポートを一時的に使う"],
    #   "エラー": {}
    # }

    @classmethod
    def setUpClass(cls):
        spec = importlib.util.spec_from_file_location("serve", SERVER_PATH)
        serve = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(serve)
        handler = type("Handler", (serve.StaticHandler,), {})
        cls.server = serve.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        cls.server.root_dir = UI_DIR.resolve()
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()
        cls.port = cls.server.server_address[1]

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()

    def get(self, path):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        conn.request("GET", path)
        response = conn.getresponse()
        body = response.read()
        conn.close()
        return response.status, body

    def test_pages_are_served(self):
        for path in ("/league_dashboard/index.html", "/league_dashboard/app.js", "/league_dashboard/league_logic.js", "/league_dashboard/style.css"):
            status, _ = self.get(path)
            self.assertEqual(status, 200, path)

    def test_index_loads_scripts(self):
        status, body = self.get("/league_dashboard/index.html")
        self.assertEqual(status, 200)
        self.assertIn(b'src="league_logic.js"', body)
        self.assertIn(b'src="app.js"', body)


class JsLogicTest(unittest.TestCase):
    # {
    #   "責務": {"JsLogicTest": "画面の計算（league_logic.js）を Node で実行して確かめる"},
    #   "副作用": ["node プロセスを起動する"],
    #   "エラー": {"SkipTest": "node が無い環境では飛ばす"}
    # }

    def test_js_logic(self):
        if shutil.which("node") is None:
            self.skipTest("node が無いため、画面の計算の検査を飛ばします")
        result = subprocess.run(["node", str(JS_TEST)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
