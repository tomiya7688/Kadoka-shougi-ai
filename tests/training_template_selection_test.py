"""学習テンプレートの画面と選択の接続の試験（Issue #66）。

実行: python3 -m unittest tests/training_template_selection_test.py -v
画面の配信、選択 JSON の検査、Node がある時は画面の JSON 生成、torch がある時は学習率の自動推定を確認します。
"""

import importlib.util
import json
import shutil
import subprocess
import sys
import threading
import unittest
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))

from tools.learning_core import template_selection as selection_tool  # noqa: E402

UI_DIR = REPO / "ui"
CATALOG = json.loads((UI_DIR / "training_template" / "templates.json").read_text(encoding="utf-8"))


# {"責務": {"make_selection": "試験用の選択 JSON を作る"}, "処理": ["テンプレート名と値を詰める"], "引数": {"template_id": "識別子", "values": "値"}, "戻り値": {"selection": "辞書"}}
def make_selection(template_id, values):
    version = max(t["version"] for t in CATALOG["templates"] if t["template_id"] == template_id)
    return {"schema": selection_tool.SELECTION_SCHEMA, "schema_version": 1, "template_id": template_id,
            "version": version, "hyperparameters": values}


# {"責務": {"SelectionTest": "選択の検査と TrainConfig への接続を確認する"}}
class SelectionTest(unittest.TestCase):
    # {"責務": {"test_defaults_and_config": "未指定は既定値になり TrainConfig の名前に対応する"}, "処理": ["解決して変換する"], "引数": {}, "戻り値": {}}
    def test_defaults_and_config(self):
        resolved = selection_tool.resolve_selection(make_selection("policy_value_baseline", {"batch_size": 64}), CATALOG)
        fields = selection_tool.train_config_fields(resolved)
        self.assertEqual(fields["batch_size"], 64)
        self.assertEqual(set(fields), {"lr", "batch_size", "value_weight"})

    # {"責務": {"test_rejects": "範囲外・未知の項目・整数でない値・未登録を拒否する"}, "処理": ["各入力で ValueError を確認する"], "引数": {}, "戻り値": {}}
    def test_rejects(self):
        bad = [make_selection("supervised_policy", v) for v in
               ({"learning_rate": 1.0}, {"unknown": 1}, {"batch_size": 16.5}, {"epochs": True})]
        bad.append(dict(make_selection("supervised_policy", {}), version=99))
        for selection in bad:
            with self.assertRaises(ValueError):
                selection_tool.resolve_selection(selection, CATALOG)

    # {"責務": {"test_td_not_runnable": "TD は選べるが学習器の設定にはできない"}, "処理": ["変換が失敗することを確認する"], "引数": {}, "戻り値": {}}
    def test_td_not_runnable(self):
        resolved = selection_tool.resolve_selection(make_selection("td_value_baseline", {}), CATALOG)
        with self.assertRaisesRegex(ValueError, "#211"):
            selection_tool.train_config_fields(resolved)


# {"責務": {"UiTest": "画面の配信と画面側の JSON 生成を確認する"}}
class UiTest(unittest.TestCase):
    # {"責務": {"test_served": "サーバーが画面と一覧を配る"}, "処理": ["空きポートで起動して取得する"], "引数": {}, "戻り値": {}}
    def test_served(self):
        spec = importlib.util.spec_from_file_location("serve", REPO / "tools" / "ui_server" / "serve.py")
        serve = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(serve)
        server = serve.make_server(UI_DIR, 0)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            base = "http://127.0.0.1:%d/training_template/" % server.server_address[1]
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            for name in ("index.html", "app.js", "templates.json"):
                with opener.open(base + name, timeout=30) as response:
                    self.assertEqual(response.status, 200)
        finally:
            server.shutdown()
            server.server_close()

    # {"責務": {"test_browser_json": "画面が作る JSON を Python 側が受け付ける"}, "処理": ["Node で buildSelection を呼び、結果を検査する"], "引数": {}, "戻り値": {}}
    @unittest.skipUnless(shutil.which("node"), "node が無い")
    def test_browser_json(self):
        script = (
            "const a=require(process.argv[1]);const t=require(process.argv[2]).templates"
            ".find(x=>x.template_id==='supervised_policy');const i={};"
            "for(const r of t.hyperparameters)i[r.name]=String(r.default_value);"
            "console.log(a.buildSelection(t,i,true));"
        )
        ui = UI_DIR / "training_template"
        out = subprocess.run(["node", "-e", script, str(ui / "app.js"), str(ui / "templates.json")],
                             capture_output=True, text=True, check=True).stdout
        resolved = selection_tool.resolve_selection(json.loads(out), CATALOG)
        self.assertEqual(resolved["values"]["learning_rate"], selection_tool.AUTO)


# {"責務": {"EstimatorTest": "学習率の自動推定を小さな合成データで確認する"}}
@unittest.skipUnless(importlib.util.find_spec("torch"), "torch が無い")
class EstimatorTest(unittest.TestCase):
    # {"責務": {"test_estimate": "範囲内の学習率を選び、最小の検証損失の試行と一致する"}, "処理": ["小さなモデルとデータで推定する"], "引数": {}, "戻り値": {}}
    def test_estimate(self):
        import numpy as np
        import torch

        from tools.learning_core.lr_estimator import estimate_learning_rate
        from tools.learning_core.models import ModelSpec

        torch.set_num_threads(1)
        rng = np.random.default_rng(0)
        x = (rng.random((128, 9)) < 0.5).astype(np.float32)
        pi = np.eye(3, dtype=np.float32)[x[:, :3].argmax(axis=1)]
        v = (x[:, 0] - x[:, 1]).astype(np.float32)
        spec = ModelSpec("residual_mlp", (1, 3, 3), 3, width=2, depth=1)
        lr, trials = estimate_learning_rate(x, pi, v, spec, batch_size=32, epochs=1)
        self.assertTrue(1e-5 <= lr <= 1e-1)
        self.assertEqual(min(t["val_loss"] for t in trials),
                         next(t["val_loss"] for t in trials if t["learning_rate"] == lr))


if __name__ == "__main__":
    unittest.main()
