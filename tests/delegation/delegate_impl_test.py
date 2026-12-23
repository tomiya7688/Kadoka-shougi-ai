"""delegate_impl.py（主担当の直接編集の拒否と、サブエージェントのモデル指定の検査）を検査する unittest。"""

from __future__ import annotations

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
HOOK_PATH = REPO_ROOT / ".claude" / "hooks" / "delegate_impl.py"

# フックを import して関数を直接検査する。
_spec = importlib.util.spec_from_file_location("delegate_impl", HOOK_PATH)
delegate_impl = importlib.util.module_from_spec(_spec)
assert _spec.loader is not None
_spec.loader.exec_module(delegate_impl)

# 一時フォルダの判定を外部の環境から切り離すための変数。
TEMP_KEYS = ("TMPDIR", "TEMP", "TMP", "LOCALAPPDATA", "CLAUDE_ALLOW_DIRECT_IMPL", "USERPROFILE")


class DelegateImplTest(unittest.TestCase):
    """フックの判定関数と、標準入力から動く main を検査する。"""

    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        base = Path(self._tmp.name).resolve()
        self.project = base / "project"
        self.home = base / "home"
        self.project.mkdir()
        self.home.mkdir()
        # 一時フォルダの下にある場合の除外を避けるため、標準の一時フォルダを別の場所に差し替える。
        patcher = mock.patch("tempfile.gettempdir", return_value=str(base / "no-such-temp"))
        patcher.start()
        self.addCleanup(patcher.stop)
        env = {key: "" for key in TEMP_KEYS}
        env["HOME"] = str(self.home)
        env["CLAUDE_PROJECT_DIR"] = str(self.project)
        env_patcher = mock.patch.dict(os.environ, env)
        env_patcher.start()
        self.addCleanup(env_patcher.stop)
        for key in TEMP_KEYS:
            os.environ.pop(key, None)
        os.environ["HOME"] = str(self.home)
        os.environ["CLAUDE_PROJECT_DIR"] = str(self.project)

    # {
    #   "責務": {"edit_input": "Edit ツールの入力と呼び出し元の cwd を作る"},
    #   "処理": ["file_path を入れた入力の辞書を返す"],
    #   "引数": {"path": "対象のパス"},
    #   "戻り値": {"data": "フックの入力全体（tool_input と cwd を含む）"}
    # }
    def edit_data(self, path: str, agent_id: str | None = None) -> dict:
        data = {"tool_name": "Edit", "tool_input": {"file_path": path}, "cwd": str(self.project)}
        if agent_id:
            data["agent_id"] = agent_id
        return data

    def test_main_agent_source_edit_is_denied(self) -> None:
        target = str(self.project / "src" / "a.py")
        reason = delegate_impl.check_edit(self.edit_data(target), {"file_path": target})
        self.assertEqual(reason, delegate_impl.EDIT_REASON)

    def test_subagent_source_edit_is_allowed(self) -> None:
        target = str(self.project / "src" / "a.py")
        data = self.edit_data(target, agent_id="agent-1")
        self.assertIsNone(delegate_impl.check_edit(data, {"file_path": target}))

    def test_non_source_extension_is_allowed(self) -> None:
        target = str(self.project / "doc" / "a.md")
        self.assertIsNone(delegate_impl.check_edit(self.edit_data(target), {"file_path": target}))

    def test_trailing_dot_and_space_do_not_hide_source_extension(self) -> None:
        target = str(self.project / "a.py. ")
        self.assertEqual(delegate_impl.check_edit(self.edit_data(target), {"file_path": target}), delegate_impl.EDIT_REASON)

    def test_home_claude_settings_folder_is_exempt(self) -> None:
        target = str(self.home / ".claude" / "hooks" / "custom.py")
        self.assertIsNone(delegate_impl.check_edit(self.edit_data(target), {"file_path": target}))

    def test_worktree_under_home_claude_is_not_exempt(self) -> None:
        target = str(self.home / ".claude" / "worktrees" / "w" / "a.py")
        self.assertEqual(delegate_impl.check_edit(self.edit_data(target), {"file_path": target}), delegate_impl.EDIT_REASON)

    def test_temp_folder_outside_project_is_exempt(self) -> None:
        scratch = Path(self._tmp.name).resolve() / "scratch"
        scratch.mkdir()
        with mock.patch("tempfile.gettempdir", return_value=str(scratch)):
            target = str(scratch / "work.py")
            self.assertIsNone(delegate_impl.check_edit(self.edit_data(target), {"file_path": target}))

    def test_agent_with_model_is_allowed(self) -> None:
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "general-purpose", "model": "haiku"}}
        self.assertIsNone(delegate_impl.check_agent(data, data["tool_input"]))

    def test_generic_agent_without_model_is_denied(self) -> None:
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "general-purpose"}, "cwd": str(self.project)}
        self.assertEqual(delegate_impl.check_agent(data, data["tool_input"]), delegate_impl.AGENT_REASON)

    def test_agent_without_type_is_denied(self) -> None:
        data = {"tool_name": "Agent", "tool_input": {}, "cwd": str(self.project)}
        self.assertEqual(delegate_impl.check_agent(data, data["tool_input"]), delegate_impl.AGENT_REASON)

    def test_definition_without_model_is_denied(self) -> None:
        agents = self.project / ".claude" / "agents"
        agents.mkdir(parents=True)
        (agents / "implementer-x.md").write_text("---\nname: implementer-x\ntools: Read\n---\n本文\n", encoding="utf-8")
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "implementer-x"}, "cwd": str(self.project)}
        self.assertEqual(delegate_impl.check_agent(data, data["tool_input"]), delegate_impl.AGENT_REASON)

    def test_definition_with_model_is_allowed(self) -> None:
        agents = self.project / ".claude" / "agents"
        agents.mkdir(parents=True)
        (agents / "implementer-y.md").write_text("---\nname: implementer-y\nmodel: sonnet\n---\n", encoding="utf-8")
        data = {"tool_name": "Agent", "tool_input": {"subagent_type": "implementer-y"}, "cwd": str(self.project)}
        self.assertIsNone(delegate_impl.check_agent(data, data["tool_input"]))

    def test_plugin_and_fork_types_are_allowed(self) -> None:
        for name in ("plugin:tool:agent", "fork"):
            data = {"tool_name": "Agent", "tool_input": {"subagent_type": name}, "cwd": str(self.project)}
            self.assertIsNone(delegate_impl.check_agent(data, data["tool_input"]), name)

    def run_main(self, data: object, env_extra: dict[str, str] | None = None) -> subprocess.CompletedProcess:
        env = {key: value for key, value in os.environ.items() if key not in TEMP_KEYS}
        env["HOME"] = str(self.home)
        env["CLAUDE_PROJECT_DIR"] = str(self.project)
        env.update(env_extra or {})
        payload = data if isinstance(data, bytes) else json.dumps(data).encode("utf-8")
        return subprocess.run(
            [sys.executable, str(HOOK_PATH)],
            input=payload,
            capture_output=True,
            env=env,
            check=False,
        )

    def test_main_prints_deny_json_for_main_agent_edit(self) -> None:
        target = str(self.project / "a.py")
        result = self.run_main(self.edit_data(target))
        self.assertEqual(result.returncode, 0)
        output = json.loads(result.stdout.decode("utf-8"))
        self.assertEqual(output["hookSpecificOutput"]["permissionDecision"], "deny")

    def test_main_is_silent_when_escape_variable_is_set(self) -> None:
        target = str(self.project / "a.py")
        result = self.run_main(self.edit_data(target), {"CLAUDE_ALLOW_DIRECT_IMPL": "1"})
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b"")

    def test_main_ignores_broken_input_without_failing(self) -> None:
        result = self.run_main(b"not json")
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b"")


if __name__ == "__main__":
    unittest.main()
