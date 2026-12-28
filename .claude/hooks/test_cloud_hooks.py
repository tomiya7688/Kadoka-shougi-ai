"""クラウド用フック（guard_cloud.py・prompt_cloud.py）の単体・結合テスト。

実行: python3 -m unittest discover -s .claude/hooks -p "test_*.py"
標準ライブラリだけを使う。秘密らしい文字列は実行時に組み立て、リポジトリに実値を置かない。
"""

import importlib.util
import json
import os
import subprocess
import sys
import unittest

HOOK_DIR = os.path.dirname(os.path.abspath(__file__))


def load_module(name, filename):
    # 目的: ハイフンを含まないファイル名のフックを、importしてテストから関数を呼べるようにする
    spec = importlib.util.spec_from_file_location(name, os.path.join(HOOK_DIR, filename))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


# 目的: guard_cloud.py の判定関数をテストから直接呼ぶための読み込み（__main__ 以外では main を実行しない）
guard = load_module("guard_cloud", "guard_cloud.py")


# {"責務":{"run_hook":"フックをサブプロセスとして起動し、入力JSONを渡して終了コードと出力を返す"},
#  "処理":["入力をJSON文字列にする","python3でフックを起動する","終了コードと標準出力・標準エラーを返す"],
#  "引数":{"filename":"フックのファイル名","payload":"フックへ渡す辞書"},
#  "戻り値":{"rc":"終了コード","stdout":"標準出力","stderr":"標準エラー"},
#  "副作用":{"subprocess":"フックプロセスを1回起動する"}}
def run_hook(filename, payload):
    proc = subprocess.run(
        [sys.executable, os.path.join(HOOK_DIR, filename)],
        input=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
        capture_output=True,
        timeout=30,
    )
    return proc.returncode, proc.stdout.decode("utf-8"), proc.stderr.decode("utf-8")


def bash(command, **extra):
    inp = {"command": command}
    inp.update(extra)
    return {"tool_name": "Bash", "tool_input": inp}


class LeakKindTest(unittest.TestCase):
    """目的: コミット・push・外部送信の入力に含まれる漏えいしやすい内容を検出できることを確認する"""

    def test_commit_with_windows_user_path_is_detected(self):
        cmd = 'git commit -m "C:\\Users\\alice\\memo"'
        self.assertEqual(guard.leak_kind("Bash", cmd, {"command": cmd}), "ローカル絶対パス")

    def test_push_with_project_drive_path_is_detected(self):
        cmd = "git push origin E:/projects/app"
        self.assertEqual(guard.leak_kind("Bash", cmd, {"command": cmd}), "ローカル絶対パス")

    def test_gh_api_with_secret_like_token_is_detected(self):
        token = "ghp_" + "a" * 12
        cmd = "gh api repos/x/y -f body=" + token
        self.assertEqual(guard.leak_kind("Bash", cmd, {"command": cmd}), "秘密らしい文字列")

    def test_curl_with_secret_like_key_is_detected(self):
        key = "sk-" + "b" * 12
        cmd = "curl -H 'Authorization: " + key + "' https://example.invalid"
        self.assertEqual(guard.leak_kind("Bash", cmd, {"command": cmd}), "秘密らしい文字列")

    def test_web_tool_input_with_local_path_is_detected(self):
        inp = {"url": "https://example.invalid", "prompt": "C:\\Users\\bob"}
        self.assertEqual(guard.leak_kind("WebFetch", "", inp), "ローカル絶対パス")

    def test_ordinary_commands_are_not_inspected(self):
        # 目的: git add・ls・テスト実行は、パスが含まれても誤検知しないことを確認する
        cmd = "ls E:/projects/app && git add docs/a.md && ctest --test-dir build"
        self.assertIsNone(guard.leak_kind("Bash", cmd, {"command": cmd}))

    def test_outbound_command_without_leak_is_allowed(self):
        cmd = "git push -u origin ccr-branch"
        self.assertIsNone(guard.leak_kind("Bash", cmd, {"command": cmd}))


class GuardEndToEndTest(unittest.TestCase):
    """目的: フックを実際に起動し、違反時の終了コードと許可時の挙動を確認する"""

    def test_long_foreground_sleep_is_denied(self):
        rc, _, err = run_hook("guard_cloud.py", bash("sleep 30"))
        self.assertEqual(rc, 2)
        self.assertIn("5秒超", err)

    def test_long_sleep_in_background_is_allowed(self):
        rc, _, _ = run_hook("guard_cloud.py", bash("sleep 30", run_in_background=True))
        self.assertEqual(rc, 0)

    def test_commit_with_local_path_is_denied_without_echoing_value(self):
        rc, _, err = run_hook("guard_cloud.py", bash('git commit -m "C:\\Users\\alice"'))
        self.assertEqual(rc, 2)
        self.assertIn("ローカル絶対パス", err)
        # 目的: 検出した値そのものを表示しないことを確認する
        self.assertNotIn("alice", err)

    def test_unparseable_input_is_allowed_with_reason(self):
        proc = subprocess.run(
            [sys.executable, os.path.join(HOOK_DIR, "guard_cloud.py")],
            input=b"{not json",
            capture_output=True,
            timeout=30,
        )
        self.assertEqual(proc.returncode, 0)
        self.assertIn("解析できない", proc.stderr.decode("utf-8"))


class PromptHookTest(unittest.TestCase):
    """目的: 単独の「次」には読み替え指示を添え、すべての入力に並列作業の確認を添えることを確認する"""

    def test_next_word_adds_context(self):
        rc, out, _ = run_hook("prompt_cloud.py", {"prompt": "次"})
        self.assertEqual(rc, 0)
        data = json.loads(out)
        self.assertEqual(data["hookSpecificOutput"]["hookEventName"], "UserPromptSubmit")
        self.assertIn("[自動読み替え]", data["hookSpecificOutput"]["additionalContext"])

    def test_next_word_with_spaces_and_case_adds_context(self):
        _, out, _ = run_hook("prompt_cloud.py", {"prompt": "  Next \n"})
        self.assertIn("additionalContext", out)

    def test_other_prompt_adds_only_parallel_reminder(self):
        _, out, _ = run_hook("prompt_cloud.py", {"prompt": "次の章を書いて"})
        context = json.loads(out)["hookSpecificOutput"]["additionalContext"]
        self.assertIn("並列", context)
        self.assertNotIn("[自動読み替え]", context)


if __name__ == "__main__":
    unittest.main()
