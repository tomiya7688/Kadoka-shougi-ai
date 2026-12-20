"""delegate_impl.py のモデル上限（sonnet 5 件、opus 0 件）を確かめるテスト。
実行: python3 .claude/hooks/test_model_quota.py
台帳は一時フォルダに作るため、利用者の台帳には触れない。
"""

import importlib.util
import json
import os
import tempfile
import unittest

HOOK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "delegate_impl.py")


def load_hook():
    # {
    #   "責務": {"load_hook": "delegate_impl.py を別名で読み込む"},
    #   "処理": ["ファイルの場所から仕様を作る", "モジュールを実行して返す"],
    #   "引数": {},
    #   "戻り値": {"module": "読み込んだフックのモジュール"}
    # }
    spec = importlib.util.spec_from_file_location("delegate_impl_under_test", HOOK)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ModelQuotaTest(unittest.TestCase):
    # {
    #   "責務": {"ModelQuotaTest": "モデル上限の拒否・通過・解除を検査する"},
    #   "処理": ["一時フォルダの台帳を使う", "haiku は常に通す", "上限を超えた sonnet と opus を拒否する", "上限解除の環境変数で通す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": {"台帳": "一時フォルダに台帳ファイルを作る"}
    # }
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.old_tmpdir = os.environ.get("TMPDIR")
        os.environ["TMPDIR"] = self.tmp.name
        tempfile.tempdir = None
        self.hook = load_hook()
        self.ledger = self.hook.ledger_path()
        os.environ.pop("CLAUDE_MODEL_QUOTA_OVERRIDE", None)

    def tearDown(self):
        os.environ.pop("CLAUDE_MODEL_QUOTA_OVERRIDE", None)
        if self.old_tmpdir is None:
            os.environ.pop("TMPDIR", None)
        else:
            os.environ["TMPDIR"] = self.old_tmpdir
        tempfile.tempdir = None
        self.tmp.cleanup()

    def write_ledger(self, counts):
        # {
        #   "責務": {"write_ledger": "台帳に件数を書く"},
        #   "処理": ["件数を JSON で書く"],
        #   "引数": {"counts": "モデル名と件数の辞書"},
        #   "戻り値": {},
        #   "副作用": {"台帳": "台帳ファイルを上書きする"}
        # }
        with open(self.ledger, "w", encoding="utf-8") as handle:
            json.dump(counts, handle)

    def test_haiku_always_passes(self):
        self.write_ledger({"sonnet": 99})
        self.assertIsNone(self.hook.check_agent({}, {"model": "haiku"}))

    def test_sonnet_passes_under_quota_and_counts(self):
        self.write_ledger({"sonnet": 4})
        self.assertIsNone(self.hook.check_agent({}, {"model": "sonnet"}))
        with open(self.ledger, encoding="utf-8") as handle:
            self.assertEqual(json.load(handle)["sonnet"], 5)

    def test_sonnet_over_quota_is_denied(self):
        self.write_ledger({"sonnet": 5})
        self.assertIsNotNone(self.hook.check_agent({}, {"model": "sonnet"}))

    def test_opus_is_denied_without_user_instruction(self):
        self.write_ledger({})
        self.assertIsNotNone(self.hook.check_agent({}, {"model": "opus"}))

    def test_definition_model_is_also_counted(self):
        self.write_ledger({"sonnet": 5})
        # 定義ファイルの model で指定された場合も上限を見る
        self.assertIsNotNone(self.hook.check_quota("sonnet"))

    def test_override_env_allows(self):
        self.write_ledger({"sonnet": 5})
        os.environ["CLAUDE_MODEL_QUOTA_OVERRIDE"] = "1"
        self.assertIsNone(self.hook.check_agent({}, {"model": "sonnet"}))


if __name__ == "__main__":
    unittest.main()
