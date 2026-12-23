"""PreToolUse フック delegate_impl.py（Issue #169）の単体・結合テスト。

実行: python3 -m unittest discover -s .claude/hooks -p "test_*.py"
標準ライブラリだけを使う。判定の対象は実際のリポジトリ内のパスにして、一時フォルダの除外規則に依存しない。
"""

import importlib.util
import json
import os
import subprocess
import sys
import unittest

HOOK_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(HOOK_DIR, "..", ".."))
HOOK_PATH = os.path.join(HOOK_DIR, "delegate_impl.py")


# {"責務":{"load_module":"フックを import して、判定関数をテストから直接呼べるようにする"},
#  "処理":["フックのパスから spec を作る","モジュールを作って実行する（__main__ 以外では main は動かない）"],
#  "引数":{},
#  "戻り値":{"module":"読み込んだフックのモジュール"}}
def load_module():
    spec = importlib.util.spec_from_file_location("delegate_impl", HOOK_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


hook = load_module()


# {"責務":{"edit_payload":"Edit 系ツールの入力を、フックへ渡す形の辞書にする"},
#  "処理":["ツール名と入力をまとめる","主担当か (agent_id の有無) を設定する"],
#  "引数":{"tool":"ツール名","path":"編集するパス","agent_id":"サブエージェントの識別子。主担当なら None"},
#  "戻り値":{"payload":"フックへ渡す辞書"}}
def edit_payload(tool, path, agent_id=None):
    data = {"tool_name": tool, "tool_input": {"file_path": path}, "cwd": REPO_ROOT}
    if agent_id:
        data["agent_id"] = agent_id
    return data


class DelegateImplRuleTest(unittest.TestCase):
    """目的: 主担当のソース編集とサブエージェントのモデル未指定を正しく判定できることを確認する"""

    def setUp(self):
        # 目的: 除外規則（一時フォルダ）の影響を受けないよう、プロジェクトを実リポジトリに向ける
        self.saved = os.environ.get("CLAUDE_PROJECT_DIR")
        os.environ["CLAUDE_PROJECT_DIR"] = REPO_ROOT

    def tearDown(self):
        if self.saved is None:
            os.environ.pop("CLAUDE_PROJECT_DIR", None)
        else:
            os.environ["CLAUDE_PROJECT_DIR"] = self.saved

    def test_main_agent_source_edit_is_denied(self):
        data = edit_payload("Edit", os.path.join(REPO_ROOT, "tools", "a.py"))
        self.assertEqual(hook.check_edit(data, data["tool_input"]), hook.EDIT_REASON)

    def test_main_agent_hook_source_edit_is_denied(self):
        path = os.path.join(REPO_ROOT, ".claude", "hooks", "b.py")
        data = edit_payload("Write", path)
        self.assertEqual(hook.check_edit(data, data["tool_input"]), hook.EDIT_REASON)

    def test_main_agent_document_edit_is_allowed(self):
        data = edit_payload("Edit", os.path.join(REPO_ROOT, "doc", "README.md"))
        self.assertIsNone(hook.check_edit(data, data["tool_input"]))

    def test_subagent_source_edit_is_allowed(self):
        data = edit_payload("Edit", os.path.join(REPO_ROOT, "tools", "a.py"), agent_id="sub-1")
        self.assertIsNone(hook.check_edit(data, data["tool_input"]))

    def test_agent_call_without_model_for_generic_type_is_denied(self):
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "general-purpose"}, "cwd": REPO_ROOT}
        self.assertEqual(hook.check_agent(data, data["tool_input"]), hook.AGENT_REASON)

    def test_agent_call_with_model_is_allowed(self):
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "general-purpose", "model": "haiku"}, "cwd": REPO_ROOT}
        self.assertIsNone(hook.check_agent(data, data["tool_input"]))

    def test_named_implementer_definition_with_model_is_allowed(self):
        # 目的: 定義ファイルに model がある実装担当は、呼び出しで model を省いても通すことを確認する
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "implementer"}, "cwd": REPO_ROOT}
        self.assertIsNone(hook.check_agent(data, data["tool_input"]))

    def test_unknown_plugin_or_fork_type_is_allowed(self):
        for name in ("fork", "plugin:tool"):
            data = {"tool_name": "Agent", "tool_input": {"subagent_type": name}, "cwd": REPO_ROOT}
            self.assertIsNone(hook.check_agent(data, data["tool_input"]), name)


@unittest.skipIf(os.path.isfile(os.path.join(os.path.expanduser("~"), ".claude", "hooks", "delegate_impl.py")),
                 "利用者側に同じフックがあるため、結合テストは対象外")
class DelegateImplProcessTest(unittest.TestCase):
    """目的: フックを実際のプロセスとして起動したときに、拒否の JSON が出ることを確認する"""

    # {"責務":{"run_hook":"フックを実際のプロセスとして起動し、終了コードと標準出力を返す"},
    #  "処理":["環境変数を設定して起動する","入力を JSON として渡す","終了コードと標準出力を返す"],
    #  "引数":{"payload":"フックへ渡す辞書"},
    #  "戻り値":{"rc":"終了コード","stdout":"標準出力"}}
    def run_hook(self, payload):
        env = dict(os.environ, CLAUDE_PROJECT_DIR=REPO_ROOT)
        env.pop("CLAUDE_ALLOW_DIRECT_IMPL", None)
        proc = subprocess.run(
            [sys.executable, HOOK_PATH],
            input=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
            capture_output=True,
            timeout=30,
            env=env,
        )
        return proc.returncode, proc.stdout.decode("utf-8")

    def test_main_agent_source_edit_outputs_deny(self):
        rc, out = self.run_hook(edit_payload("Edit", os.path.join(REPO_ROOT, "tools", "a.py")))
        self.assertEqual(rc, 0)
        self.assertEqual(json.loads(out)["hookSpecificOutput"]["permissionDecision"], "deny")

    def test_subagent_source_edit_outputs_nothing(self):
        rc, out = self.run_hook(edit_payload("Edit", os.path.join(REPO_ROOT, "tools", "a.py"), agent_id="sub-1"))
        self.assertEqual(rc, 0)
        self.assertEqual(out, "")


if __name__ == "__main__":
    unittest.main()
