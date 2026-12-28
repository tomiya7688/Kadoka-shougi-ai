"""AI手法 Manifest から共通 Pool 登録の基本項目を作る入口の試験（Issue #205）。

実行: python3 -I tests/ai_technique_manifest_registration_test.py -v
"""

import copy
import json
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "ai_technique"))

import manifest_registration as mr  # noqa: E402

EXAMPLES = REPO / "doc" / "ai" / "schemas" / "ai_technique_manifest_examples_v1.json"


# {
#   "責務": {"ManifestRegistrationTest": "Manifest から登録の基本項目を作る入口を、例と不正な入力で検証する"},
#   "処理": ["例の 3 件を読み込み、各試験で使う"],
#   "補足": ["試験は標準ライブラリの unittest だけを使う"]
# }
class ManifestRegistrationTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "試験の前に、例の Manifest を読み込む"},
    #   "処理": ["examples のファイルを UTF-8 の JSON として読み、self.examples に入れる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし"
    # }
    def setUp(self):
        self.examples = json.loads(EXAMPLES.read_text(encoding="utf-8"))

    # {
    #   "責務": {"test_examples_pass_schema": "例の 3 件が schema に合格することを確かめる"},
    #   "処理": ["各例に manifest_errors を適用し、違反が空であることを確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_examples_pass_schema(self):
        for manifest in self.examples:
            self.assertEqual(mr.manifest_errors(manifest), [], manifest["technique_id"])

    # {
    #   "責務": {"test_examples_map_to_base_fields": "例から登録の基本項目が正しく作られることを確かめる"},
    #   "処理": ["各例に to_registration_base を適用し、技法の識別子・層・学習の判定・checkpoint 対応を比べる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_examples_map_to_base_fields(self):
        for manifest in self.examples:
            base = mr.to_registration_base(manifest)
            self.assertEqual(base["technique_id"], manifest["technique_id"])
            self.assertEqual(base["layer"], manifest["layer"])
            self.assertEqual(base["is_learning"], manifest["kind"] == "experimental")
            self.assertEqual(base["supports_checkpoint"], manifest["supports_checkpoint"])

    # {
    #   "責務": {"test_layer_any_is_rejected": "layer が any の Manifest が拒否されることを確かめる"},
    #   "処理": ["例の 1 件の layer を any にし、to_registration_base が ValueError を送出することを確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_layer_any_is_rejected(self):
        manifest = copy.deepcopy(self.examples[0])
        manifest["layer"] = "any"
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)

    # {
    #   "責務": {"test_learning_without_checkpoint_is_rejected": "学習の個体で checkpoint に非対応の Manifest が拒否されることを確かめる"},
    #   "処理": ["experimental の例で supports_checkpoint を false にし、ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_learning_without_checkpoint_is_rejected(self):
        manifest = copy.deepcopy(next(m for m in self.examples if m["kind"] == "experimental"))
        manifest["supports_checkpoint"] = False
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)

    # {
    #   "責務": {"test_unknown_key_is_rejected": "定義されていない項目を持つ Manifest が拒否されることを確かめる"},
    #   "処理": ["例に checkpoint_path を追加し、ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_unknown_key_is_rejected(self):
        manifest = copy.deepcopy(self.examples[0])
        manifest["checkpoint_path"] = "models/x.bin"
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)

    # {
    #   "責務": {"test_schema_violation_is_rejected": "technique_id の形式違反の Manifest が拒否されることを確かめる"},
    #   "処理": ["例の technique_id を形式に合わない値にし、ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_schema_violation_is_rejected(self):
        manifest = copy.deepcopy(self.examples[0])
        manifest["technique_id"] = "Bad Id"
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)


    # {
    #   "責務": {"test_missing_license_is_rejected": "出典のライセンスが無い Manifest が拒否されることを確かめる（Issue #209）"},
    #   "処理": ["例の source から license を取り除き、ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_missing_license_is_rejected(self):
        manifest = copy.deepcopy(self.examples[0])
        del manifest["source"]["license"]
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)

    # {
    #   "責務": {"test_unknown_variant_is_rejected": "定義されていない variant の Manifest が拒否されることを確かめる（Issue #209）"},
    #   "処理": ["例の variant を medium にし、ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_unknown_variant_is_rejected(self):
        manifest = copy.deepcopy(self.examples[0])
        manifest["variant"] = "medium"
        with self.assertRaises(ValueError):
            mr.to_registration_base(manifest)


if __name__ == "__main__":
    unittest.main()
