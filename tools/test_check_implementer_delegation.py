"""check_implementer_delegation.py（Issue #169）の単体・結合テスト。

実行: python3 -m unittest discover -s tools -p "test_check_implementer_delegation.py"
標準ライブラリだけを使う。一時フォルダに最小の構成を作って検査する。
"""

import importlib.util
import json
import shutil
import tempfile
import unittest
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOLS_DIR.parent


# {"責務":{"load_module":"ハイフンを含まないファイル名のツールを import して、テストから関数を呼べるようにする"},
#  "処理":["ツールのパスから spec を作る","モジュールを作って実行する"],
#  "引数":{},
#  "戻り値":{"module":"読み込んだツールのモジュール"}}
def load_module():
    spec = importlib.util.spec_from_file_location("check_implementer_delegation", TOOLS_DIR / "check_implementer_delegation.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


checker = load_module()

# 正しい定義ファイルの内容（name と model を基準どおりに書く）
GOOD_AGENT = "---\nname: {name}\ndescription: 試験用\nmodel: {model}\ntools: Read, Edit\n---\n\n本文\n"
GOOD_SETTINGS = {
    "hooks": {
        "PreToolUse": [
            {"matcher": "Edit|Write|NotebookEdit|Agent|Task", "hooks": [{"type": "command", "command": "python3 x/delegate_impl.py"}]}
        ]
    }
}


# {"責務":{"make_root":"一時フォルダに、基準どおりの定義と設定を持つ最小のリポジトリを作る"},
#  "処理":["agents フォルダを作り、3件の定義を書く","settings.json を書く"],
#  "引数":{"root":"作成先のフォルダ"},
#  "戻り値":{},
#  "副作用":{"file":"定義ファイルと settings.json を書く"}}
def make_root(root):
    agents = root / ".claude" / "agents"
    agents.mkdir(parents=True)
    for name, model in checker.EXPECTED_MODELS.items():
        (agents / f"{name}.md").write_text(GOOD_AGENT.format(name=name, model=model), encoding="utf-8")
    (root / ".claude" / "settings.json").write_text(json.dumps(GOOD_SETTINGS), encoding="utf-8")


class ImplementerDelegationCheckTest(unittest.TestCase):
    """目的: 実装担当の定義とフック登録の規則違反を検出でき、正しい構成は通すことを確認する"""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.root = self.tmp / "repo"
        self.root.mkdir()
        make_root(self.root)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def test_correct_layout_has_no_problem(self):
        self.assertEqual(checker.check_agents(self.root / ".claude" / "agents"), [])
        self.assertEqual(checker.check_hook_registration(self.root / ".claude" / "settings.json"), [])

    def test_wrong_model_is_detected(self):
        path = self.root / ".claude" / "agents" / "implementer.md"
        path.write_text(GOOD_AGENT.format(name="implementer", model="sonnet"), encoding="utf-8")
        problems = checker.check_agents(self.root / ".claude" / "agents")
        self.assertEqual(len(problems), 1)
        self.assertIn("model が haiku ではありません", problems[0])

    def test_missing_definition_is_detected(self):
        (self.root / ".claude" / "agents" / "implementer-opus.md").unlink()
        problems = checker.check_agents(self.root / ".claude" / "agents")
        self.assertEqual(len(problems), 1)
        self.assertIn("定義ファイルがありません", problems[0])

    def test_name_mismatch_is_detected(self):
        path = self.root / ".claude" / "agents" / "implementer-sonnet.md"
        path.write_text(GOOD_AGENT.format(name="other", model="sonnet"), encoding="utf-8")
        problems = checker.check_agents(self.root / ".claude" / "agents")
        self.assertTrue(any("name が implementer-sonnet ではありません" in p for p in problems))

    def test_missing_hook_registration_is_detected(self):
        (self.root / ".claude" / "settings.json").write_text(json.dumps({"hooks": {}}), encoding="utf-8")
        problems = checker.check_hook_registration(self.root / ".claude" / "settings.json")
        self.assertEqual(len(problems), 1)
        self.assertIn("登録されていません", problems[0])

    def test_matcher_missing_agent_tool_is_detected(self):
        settings = json.loads(json.dumps(GOOD_SETTINGS))
        settings["hooks"]["PreToolUse"][0]["matcher"] = "Edit|Write|NotebookEdit"
        (self.root / ".claude" / "settings.json").write_text(json.dumps(settings), encoding="utf-8")
        problems = checker.check_hook_registration(self.root / ".claude" / "settings.json")
        self.assertEqual(len(problems), 1)
        self.assertIn("Agent, Task", problems[0])

    def test_broken_settings_json_is_detected(self):
        (self.root / ".claude" / "settings.json").write_text("{", encoding="utf-8")
        problems = checker.check_hook_registration(self.root / ".claude" / "settings.json")
        self.assertEqual(len(problems), 1)
        self.assertIn("読めません", problems[0])


class RealRepositoryTest(unittest.TestCase):
    """目的: 実際のリポジトリの実装担当の定義とフック登録が規則どおりであることを確認する"""

    def test_repository_layout_passes(self):
        self.assertEqual(checker.check_agents(REPO_ROOT / ".claude" / "agents"), [])
        self.assertEqual(checker.check_hook_registration(REPO_ROOT / ".claude" / "settings.json"), [])


if __name__ == "__main__":
    unittest.main()
