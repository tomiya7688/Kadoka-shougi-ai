"""学習器の画面と、一覧・学習の起動の検査（標準ライブラリの unittest）。

実行: python3 tests/ui_learner_test.py <kadoka_family_learner のパス>
"""

import http.client
import importlib.util
import json
import sys
import tempfile
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
CLI = None


class LearnerUiTest(unittest.TestCase):
    # {
    #   "責務": { "LearnerUiTest": "画面の配信、registry の一覧、学習の起動と拒否を確かめる" },
    #   "副作用": ["127.0.0.1 の空きポートと一時ディレクトリを使う", "学習の CLI を起動する"]
    # }
    @classmethod
    def setUpClass(cls):
        spec = importlib.util.spec_from_file_location("serve", REPO / "tools" / "ui_server" / "serve.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        cls.work = tempfile.TemporaryDirectory()
        cls.server = module.make_server(REPO / "ui", 0, CLI, cls.work.name)
        cls.port = cls.server.server_address[1]
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=5)
        cls.work.cleanup()

    # {
    #   "責務": { "_call": "要求を1回送り、状態と本文を返す" },
    #   "引数": { "method": "メソッド", "path": "パス", "body": "本文", "headers": "ヘッダ" },
    #   "戻り値": { "result": "(状態コード, 本文)" }
    # }
    def _call(self, method, path, body=None, headers=None):
        conn = http.client.HTTPConnection("127.0.0.1", self.port, timeout=60)
        try:
            conn.request(method, path, body, headers or {})
            response = conn.getresponse()
            return response.status, response.read()
        finally:
            conn.close()

    # {
    #   "責務": { "_train": "学習の要求を JSON で送る" },
    #   "引数": { "request": "要求の辞書" },
    #   "戻り値": { "result": "(状態コード, 本文の辞書)" }
    # }
    def _train(self, **request):
        status, body = self._call("POST", "/api/learners/train", json.dumps(request), {"Content-Type": "application/json"})
        return status, json.loads(body)

    # {
    #   "責務": { "test_page_and_list": "画面が配られ、一覧に12系統があることを確かめる" }
    # }
    def test_page_and_list(self):
        for path in ("/learner/index.html", "/learner/app.js"):
            self.assertEqual(self._call("GET", path)[0], 200)
        status, body = self._call("GET", "/api/learners")
        self.assertEqual(status, 200)
        self.assertEqual(len(json.loads(body)["learners"]), 12)

    # {
    #   "責務": { "test_train_every_learner": "一覧の全学習器で学習でき、モデルが保存されることを確かめる" }
    # }
    def test_train_every_learner(self):
        for learner in json.loads(self._call("GET", "/api/learners")[1])["learners"]:
            family = learner["family"]
            status, body = self._train(learner=family, name="m-" + family, params={"epochs": "2"}, seed="3")
            self.assertEqual(status, 200, body)
            self.assertTrue((Path(self.work.name) / ("m-" + family + ".model")).is_file())

    # {
    #   "責務": { "test_data_resume_and_errors": "データ指定、上書き拒否、再開、不正な要求の拒否を確かめる" }
    # }
    def test_data_resume_and_errors(self):
        data = "g1\ts0\ta\t0\t1\t1\t1\ta,b\t-\n"
        request = dict(learner="value", name="real", params={}, data=data, dataset_version="d1")
        self.assertEqual(self._train(**request)[0], 200)
        self.assertEqual(self._train(**request)[0], 400)
        status, body = self._train(resume=True, **request)
        self.assertEqual((status, body["epochs_done"]), (200, 20))
        self.assertEqual(self._train(resume=True, **dict(request, params={"learning_rate": "0.5"}))[0], 400)
        self.assertEqual(self._train(learner="value", name="no-version", params={}, data=data)[0], 400)
        self.assertEqual(self._train(learner="value", name="../x", params={})[0], 400)
        self.assertEqual(self._train(learner="nothing", name="y", params={})[0], 400)
        self.assertEqual(self._call("POST", "/api/learners/train", "{}", {"Content-Type": "text/plain"})[0], 415)
        headers = {"Content-Type": "application/json", "Host": "example.com"}
        self.assertEqual(self._call("POST", "/api/learners/train", "{}", headers)[0], 403)
        self.assertEqual(self._call("POST", "/learner/index.html", "{}")[0], 405)


if __name__ == "__main__":
    CLI = sys.argv.pop(1)
    unittest.main()
