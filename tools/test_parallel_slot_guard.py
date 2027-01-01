"""並列担当の枠数検査と残作業の数え方の試験。

実行: python3 -I -m unittest discover -s tools -p 'test_parallel*.py'
JSON 風コメント:
{
  "責務": { "main": "台帳の更新・枠数の判定・残作業の分類・保留の禁止語を試験する" },
  "引数": { "なし": "標準ライブラリだけで動く" },
  "戻り値": { "exit": "全試験が通れば 0" },
  "副作用": { "tempdir": "一時ディレクトリに台帳を作って消す" }
}
"""
import importlib.util
import json
import os
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load_module(name: str, filename: str):
    # {
    #   責務: [load_module: tools の隣のスクリプトを読み込む]
    #   引数: [name: モジュール名] [filename: ファイル名]
    #   戻り値: [module: 読み込んだモジュール]
    # }
    spec = importlib.util.spec_from_file_location(name, HERE / filename)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


guard = load_module("parallel_slot_guard", "parallel_slot_guard.py")
remaining = load_module("remaining_work", "remaining_work.py")


class LedgerTests(unittest.TestCase):
    # {
    #   責務: [LedgerTests: 台帳の更新と検査を一時ディレクトリで試験する]
    # }

    def setUp(self):
        # 一時ディレクトリに空の台帳の場所を用意する
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / ".claude" / "state" / "parallel_slots.json"

    def tearDown(self):
        # 一時ディレクトリを消す
        self.tmp.cleanup()

    def test_missing_ledger_is_zero_and_short(self):
        # 台帳が無い時は実行中 0 件として不足になる
        self.assertEqual(guard.cmd_check(self.path, []), 2)

    def test_full_ledger_passes(self):
        # 16 件の実行中があれば合格する
        for i in range(16):
            guard.cmd_start(self.path, [f"t{i}", str(i + 1), f"wt{i}"])
        self.assertEqual(guard.cmd_check(self.path, []), 0)

    def test_duplicate_running_id_is_rejected(self):
        # 同じ担当 ID の二重登録は拒否する
        guard.cmd_start(self.path, ["a", "1", "wt"])
        self.assertEqual(guard.cmd_start(self.path, ["a", "2", "wt"]), 1)

    def test_done_removes_from_running(self):
        # done にした担当は実行中から外れる
        guard.cmd_start(self.path, ["a", "1", "wt"])
        self.assertEqual(guard.cmd_done(self.path, ["a", "done"]), 0)
        self.assertEqual(len(guard.running(guard.load(self.path))), 0)

    def test_hold_requires_issue_number(self):
        # 保留の理由に Issue 番号が無ければ拒否する
        self.assertEqual(guard.cmd_hold(self.path, ["候補なし"]), 1)

    def test_hold_rejects_waiting_words(self):
        # 「仕様待ち」「判断待ち」「ユーザー」を理由にした保留は拒否する
        self.assertEqual(guard.cmd_hold(self.path, ["#15 仕様待ち"]), 1)
        self.assertEqual(guard.cmd_hold(self.path, ["#15 判断待ち"]), 1)
        self.assertEqual(guard.cmd_hold(self.path, ["#15 ユーザーの確認"]), 1)

    def test_hold_with_issue_passes_and_expires(self):
        # Issue 番号つきの保留は有効で、期限を過ぎると無効になる
        self.assertEqual(guard.cmd_hold(self.path, ["#15 依存元 #217 の完了待ちではなく、残りは 0 件"]), 0)
        self.assertEqual(guard.cmd_check(self.path, []), 0)
        data = guard.load(self.path)
        data["hold"]["until"] = int(time.time()) - 1
        guard.save(self.path, data)
        self.assertEqual(guard.cmd_check(self.path, []), 2)

    def test_corrupt_ledger_is_reported_not_silent(self):
        # 壊れた台帳は不足ではなく台帳の異常として 2 を返す
        self.path.parent.mkdir(parents=True)
        self.path.write_text("{ 壊れた", encoding="utf-8")
        self.assertEqual(guard.cmd_check(self.path, []), 2)
        self.assertEqual(guard.cmd_status(self.path, []), 2)


class RemainingWorkTests(unittest.TestCase):
    # {
    #   責務: [RemainingWorkTests: 未チェック項目による残作業の分類を試験する]
    # }

    def issue(self, number, body):
        # 試験用の Issue の辞書を作る
        return {"number": number, "title": f"issue {number}", "body": body}

    def test_zero_unchecked_means_nothing_left(self):
        # 全項目がチェック済みなら残作業は 0 件になる
        result = remaining.classify([self.issue(1, "- [x] a\n- [x] b")], set())
        self.assertEqual(result["remaining"], [])
        self.assertIn("0 件", remaining.report(result))

    def test_unchecked_is_candidate_unless_running(self):
        # 未チェックの Issue は候補になり、実行中の Issue は候補から外れる
        issues = [self.issue(2, "- [ ] a\n- [x] b"), self.issue(3, "- [ ] c")]
        result = remaining.classify(issues, {"3"})
        self.assertEqual([r["number"] for r in result["candidates"]], [2])
        self.assertEqual([r["number"] for r in result["running"]], [3])

    def test_no_checkbox_is_flagged_not_candidate(self):
        # チェック項目の無い Issue は候補にせず、注意として出す
        result = remaining.classify([self.issue(4, "説明だけ")], set())
        self.assertEqual(result["candidates"], [])
        self.assertEqual(len(result["no_items"]), 1)


if __name__ == "__main__":
    unittest.main()
