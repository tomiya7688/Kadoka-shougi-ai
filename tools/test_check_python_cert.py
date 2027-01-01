#!/usr/bin/env python3
# {
#   責務: [test_check_python_cert: check_python_cert の版の比較と表示を回帰試験する（Issue #151）]
#   処理: [1: 版の文字列の変換を確かめる] [2: 最低版との比較（桁数違い・境界値）を確かめる] [3: 版が不足する時に終了コード1を返すことを確かめる]
#   引数: なし
#   戻り値: [unittest の終了コード。全て成功で0]
#   副作用: [標準出力へ試験結果を表示する。ファイルは変更しない]
#   エラー: [試験が失敗した時は終了コード1]
# }
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import check_python_cert as target  # noqa: E402


class ParseVersionTest(unittest.TestCase):
    # {
    #   責務: [test_parse: 版の文字列が数値の組になることを確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: なし
    #   エラー: 不一致は AssertionError
    # }
    def test_parse(self) -> None:
        self.assertEqual(target.parse_version("26.3"), (26, 3))
        self.assertEqual(target.parse_version("2026.11.20"), (2026, 11, 20))
        self.assertEqual(target.parse_version("1.0rc1"), (1, 0))

    # {
    #   責務: [test_parse_invalid: 数字で始まらない版が拒否されることを確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: なし
    #   エラー: 拒否されない時は AssertionError
    # }
    def test_parse_invalid(self) -> None:
        with self.assertRaises(ValueError):
            target.parse_version("dev")


class IsAtLeastTest(unittest.TestCase):
    # {
    #   責務: [test_boundary: 最低版ちょうど・直前・直後の比較を確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: なし
    #   エラー: 不一致は AssertionError
    # }
    def test_boundary(self) -> None:
        self.assertTrue(target.is_at_least((26, 2, 2), (26, 2, 2)))
        self.assertTrue(target.is_at_least((26, 3), (26, 2, 2)))
        self.assertFalse(target.is_at_least((26, 2, 1), (26, 2, 2)))
        self.assertFalse(target.is_at_least((25, 9), (26, 2, 2)))
        self.assertTrue(target.is_at_least((2026, 11, 20), (2026, 10, 19)))
        self.assertFalse(target.is_at_least((2026, 10, 18), (2026, 10, 19)))

    # {
    #   責務: [test_shorter_padded: 桁数が違う版を0埋めして比べることを確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: なし
    #   エラー: 不一致は AssertionError
    # }
    def test_shorter_padded(self) -> None:
        self.assertTrue(target.is_at_least((27,), (26, 2, 2)))
        self.assertFalse(target.is_at_least((26,), (26, 2, 2)))


class MainTest(unittest.TestCase):
    # {
    #   責務: [test_main_old_pip: pip が古い時に終了コード1を返すことを確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: 標準出力を抑止する（試験内のみ）
    #   エラー: 終了コードが違う時は AssertionError
    # }
    def test_main_old_pip(self) -> None:
        versions = {"pip": "26.2.1", "certifi": "2026.11.20"}
        with mock.patch.object(target, "installed_version", side_effect=lambda n: versions[n]):
            with mock.patch("sys.stdout"), mock.patch("sys.stderr"):
                self.assertEqual(target.main(), 1)

    # {
    #   責務: [test_main_ok: 両方の版が最低版以上なら終了コード0を返すことを確かめる]
    #   引数: なし
    #   戻り値: なし
    #   副作用: 標準出力を抑止する（試験内のみ）
    #   エラー: 終了コードが違う時は AssertionError
    # }
    def test_main_ok(self) -> None:
        versions = {"pip": "26.3", "certifi": "2026.11.20"}
        with mock.patch.object(target, "installed_version", side_effect=lambda n: versions[n]):
            with mock.patch("sys.stdout"), mock.patch("sys.stderr"):
                self.assertEqual(target.main(), 0)


if __name__ == "__main__":
    unittest.main()
