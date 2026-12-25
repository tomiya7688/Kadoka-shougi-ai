"""tools/check_delegation.py（委譲の設定の検査）と、実リポジトリの設定が通ることを検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
CHECK_PATH = REPO_ROOT / "tools" / "check_delegation.py"

_spec = importlib.util.spec_from_file_location("check_delegation", CHECK_PATH)
check_delegation = importlib.util.module_from_spec(_spec)
assert _spec.loader is not None
_spec.loader.exec_module(check_delegation)

ALL_TOOLS = "Edit|Write|NotebookEdit|Agent|Task"


def settings_with(matcher: str, command: str = "python3 .claude/hooks/delegate_impl.py") -> str:
    # {
    #   "責務": {"settings_with": "PreToolUse に delegate_impl.py の登録を持つ settings.json の本文を作る"},
    #   "処理": ["matcher と command を入れた登録を作る", "JSON 文字列にする"],
    #   "引数": {"matcher": "対象ツールの | 区切り", "command": "フックの実行コマンド"},
    #   "戻り値": {"text": "settings.json の本文"}
    # }
    data = {
        "hooks": {
            "PreToolUse": [
                {"matcher": "Bash", "hooks": [{"type": "command", "command": "python3 guard_cloud.py"}]},
                {"matcher": matcher, "hooks": [{"type": "command", "command": command}]},
            ]
        }
    }
    return json.dumps(data, ensure_ascii=False)


class CheckDelegationTest(unittest.TestCase):
    """検査関数と main の判定を、一時フォルダに作った設定で検査する。"""

    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name)
        (self.root / ".claude" / "agents").mkdir(parents=True)
        self.write_agents()
        (self.root / "AGENTS.md").write_text(
            "担当: `implementer`、`implementer-sonnet`、`implementer-opus`\n", encoding="utf-8"
        )
        (self.root / ".claude" / "settings.json").write_text(settings_with(ALL_TOOLS), encoding="utf-8")

    def write_agents(self, models: dict[str, str] | None = None) -> None:
        models = models or {"implementer": "haiku", "implementer-sonnet": "sonnet", "implementer-opus": "opus"}
        for name, model in models.items():
            body = f"---\nname: {name}\nmodel: {model}\ntools: Read, Write,\n  Edit\n---\n本文\n"
            (self.root / ".claude" / "agents" / f"{name}.md").write_text(body, encoding="utf-8")

    def test_consistent_setup_has_no_problem(self) -> None:
        self.assertEqual(check_delegation.check_delegation(self.root), [])

    def test_missing_tool_in_matcher_is_reported(self) -> None:
        problems = check_delegation.check_settings(settings_with("Edit|Write|NotebookEdit|Agent"))
        self.assertEqual(len(problems), 1)
        self.assertIn("Task", problems[0])

    def test_missing_hook_registration_is_reported(self) -> None:
        problems = check_delegation.check_settings(settings_with(ALL_TOOLS, command="python3 other.py"))
        self.assertEqual(len(problems), 1)
        self.assertIn("登録がありません", problems[0])

    def test_broken_settings_json_is_reported(self) -> None:
        problems = check_delegation.check_settings("{ broken")
        self.assertEqual(len(problems), 1)
        self.assertIn("JSON", problems[0])

    def test_wrong_model_is_reported(self) -> None:
        self.write_agents({"implementer": "sonnet", "implementer-sonnet": "sonnet", "implementer-opus": "opus"})
        problems = check_delegation.check_agent_definitions(self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn("model が haiku ではありません", problems[0])

    def test_name_mismatch_is_reported(self) -> None:
        path = self.root / ".claude" / "agents" / "implementer-opus.md"
        path.write_text("---\nname: opus-impl\nmodel: opus\n---\n", encoding="utf-8")
        problems = check_delegation.check_agent_definitions(self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn("name が implementer-opus ではありません", problems[0])

    def test_missing_definition_is_reported(self) -> None:
        (self.root / ".claude" / "agents" / "implementer-sonnet.md").unlink()
        problems = check_delegation.check_agent_definitions(self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn("担当の定義がありません", problems[0])

    def test_missing_agent_name_in_doc_is_reported(self) -> None:
        problems = check_delegation.check_agents_doc("担当: `implementer`、`implementer-opus`\n")
        self.assertEqual(len(problems), 1)
        self.assertIn("implementer-sonnet", problems[0])

    def test_missing_files_are_reported_without_crash(self) -> None:
        empty = Path(self._tmp.name) / "empty"
        empty.mkdir()
        problems = check_delegation.check_delegation(empty)
        self.assertTrue(any("settings.json" in problem for problem in problems))
        self.assertTrue(any("AGENTS.md" in problem for problem in problems))

    def test_main_returns_one_and_prints_each_problem(self) -> None:
        (self.root / ".claude" / "settings.json").write_text("{}", encoding="utf-8")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = check_delegation.main([str(self.root)])
        self.assertEqual(code, 1)
        self.assertIn("NG:", out.getvalue())

    def test_main_returns_zero_when_clean(self) -> None:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = check_delegation.main([str(self.root)])
        self.assertEqual(code, 0)
        self.assertIn("OK:", out.getvalue())

    def test_real_repository_setup_passes(self) -> None:
        self.assertEqual(check_delegation.check_delegation(REPO_ROOT), [])


if __name__ == "__main__":
    unittest.main()
