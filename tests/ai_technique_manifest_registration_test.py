"""AI手法 Manifest から共通 Pool の登録情報を作る入口の試験（Issue #205・#209）。

実行: python3 -I tests/ai_technique_manifest_registration_test.py -v
"""

import copy
import hashlib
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
    #   "責務": {"_example": "学習の有無で例の Manifest を1件選ぶ"},
    #   "処理": ["kind が experimental かどうかが一致する最初の例を返す"],
    #   "引数": {"learning": "学習の個体を選ぶなら True"},
    #   "戻り値": "例の Manifest（dict）"
    # }
    def _example(self, learning):
        return next(m for m in self.examples if (m["kind"] == "experimental") == learning)

    # {
    #   "責務": {"test_registration_hashes_follow_decision": "3つの設定 hash の入力が #208 の決定どおりであることを確かめる"},
    #   "処理": ["決定の例の値（時間 1000ms・ノード 10000）と空 map の値を比べ、search は手法の設定と制限を含むことを確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_registration_hashes_follow_decision(self):
        manifest = self._example(learning=False)
        result = mr.to_registration(
            manifest, technique_class="pure", technique_config={"seed": "7"}, time_limit_ms=1000, node_limit=10000
        )
        self.assertEqual(
            result["time_control_config_hash"],
            "sha256:7957925584117861ed81213dfb5f37a2ec58d704be1fd1facfdfc9df3240ecf9",
        )
        self.assertEqual(
            result["orchestrator_config_hash"],
            "sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a",
        )
        canonical = b'{"limits.node_limit":"10000","limits.time_limit_ms":"1000","seed":"7"}'
        self.assertEqual(result["search_config_hash"], "sha256:" + hashlib.sha256(canonical).hexdigest())
        self.assertEqual(result["technique_id"], manifest["technique_id"])
        self.assertEqual(result["technique_class"], "pure")
        self.assertEqual(result["layer"], manifest["layer"])
        self.assertEqual((result["checkpoint_id"], result["checkpoint_version"]), ("", ""))

    # {
    #   "責務": {"test_limit_config_omits_unset_and_keeps_zero": "未指定の制限はキーを入れず、0 は文字列 0 になることを確かめる"},
    #   "処理": ["全て未指定と、0 を含む指定の結果を比べる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_limit_config_omits_unset_and_keeps_zero(self):
        self.assertEqual(mr.limit_config(None, None, None), {})
        self.assertEqual(mr.limit_config(0, None, 3), {"limits.time_limit_ms": "0", "limits.depth_limit": "3"})

    # {
    #   "責務": {"test_learning_registration_keeps_checkpoint": "学習の個体が checkpoint を持つ登録情報になることを確かめる"},
    #   "処理": ["学習の例を変換し、checkpoint の値を比べる。reference の指定は拒否されることを確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_learning_registration_keeps_checkpoint(self):
        manifest = self._example(learning=True)
        arguments = {"technique_config": {}, "checkpoint_id": "td-ckpt", "checkpoint_version": "3"}
        result = mr.to_registration(manifest, technique_class="learning", **arguments)
        self.assertEqual((result["checkpoint_id"], result["checkpoint_version"]), ("td-ckpt", "3"))
        with self.assertRaises(ValueError):
            mr.to_registration(manifest, technique_class="reference", **arguments)

    # {
    #   "責務": {"test_invalid_registration_is_rejected": "分類・checkpoint・設定・制限の不正が拒否されることを確かめる"},
    #   "処理": ["正しい引数の一部を不正な値に差し替え、それぞれ ValueError を確かめる"],
    #   "引数": {"self": "試験のインスタンス"},
    #   "戻り値": "なし（失敗は assert で報告する）"
    # }
    def test_invalid_registration_is_rejected(self):
        manifest = self._example(learning=False)
        valid = {"technique_class": "reference", "technique_config": {}}
        invalid = [
            {"technique_class": "learning"},
            {"checkpoint_id": "unexpected"},
            {"technique_config": {"limits.node_limit": "1"}},
            {"technique_config": {"seed": 7}},
            {"orchestrator_config": {"mode": True}},
            {"time_limit_ms": -1},
            {"node_limit": True},
            {"depth_limit": 1.5},
        ]
        for override in invalid:
            with self.subTest(override=override), self.assertRaises(ValueError):
                mr.to_registration(manifest, **{**valid, **override})
        with self.assertRaises(ValueError):
            mr.to_registration(self._example(learning=True), technique_class="learning", technique_config={})


if __name__ == "__main__":
    unittest.main()
