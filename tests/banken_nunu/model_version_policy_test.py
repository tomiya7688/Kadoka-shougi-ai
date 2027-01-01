"""番犬ヌーヌーの model-add の版の運用判定の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import model_version_policy as mvp


# {
#   "責務": {"ModelVersionPolicyTest": "model-add の登録判定と版の形式の検査を確かめる"},
#   "処理": ["新規・同一・内容違いの判定を確かめる", "キー順に依存しないことを確かめる", "版の形式の拒否を確かめる", "登録済みと ID・版が違う入力の拒否を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、ダミーの値で検査する（ゲーム非依存の確認）"]
# }
class ModelVersionPolicyTest(unittest.TestCase):
    # {
    #   "責務": {"_manifest": "検査用の登録内容を作る"},
    #   "処理": ["固定の項目を入れる", "与えられた上書きを反映する"],
    #   "引数": {"overrides": "上書きする項目の辞書"},
    #   "戻り値": "登録内容の辞書"
    # }
    def _manifest(self, **overrides: str) -> dict[str, str]:
        base = {
            "model_id": "kadoka.shogi.banken_nunu",
            "model_version": "1.0.0",
            "artifact_sha256": "a" * 64,
            "source_kind": "user_trained",
        }
        base.update(overrides)
        return base

    # {
    #   "責務": {"test_新規は_added_になる": "登録済みが無い時に added になることを確かめる"}
    # }
    def test_新規は_added_になる(self) -> None:
        self.assertEqual(
            mvp.decide_model_add(None, self._manifest()), mvp.ModelAddDecision.ADDED
        )

    # {
    #   "責務": {"test_同じ内容は_exists_になり_キー順は問わない": "同じ内容が exists になり、キー順に依存しないことを確かめる"}
    # }
    def test_同じ内容は_exists_になり_キー順は問わない(self) -> None:
        existing = self._manifest()
        incoming = dict(reversed(list(self._manifest().items())))
        self.assertEqual(
            mvp.decide_model_add(existing, incoming), mvp.ModelAddDecision.EXISTS
        )

    # {
    #   "責務": {"test_同じ版で内容が違えば_conflict_になる": "同じ版で内容が違う時に conflict になることを確かめる"}
    # }
    def test_同じ版で内容が違えば_conflict_になる(self) -> None:
        existing = self._manifest()
        incoming = self._manifest(artifact_sha256="b" * 64)
        self.assertEqual(
            mvp.decide_model_add(existing, incoming), mvp.ModelAddDecision.CONFLICT
        )

    # {
    #   "責務": {"test_版を上げれば別の版として_added_になる": "版を上げた内容が added として扱えることを確かめる"}
    # }
    def test_版を上げれば別の版として_added_になる(self) -> None:
        existing = self._manifest()
        incoming = self._manifest(model_version="1.0.1", artifact_sha256="b" * 64)
        # 登録済みの版（1.0.1）は無いので、呼び出し側は existing に None を渡す。
        self.assertEqual(
            mvp.decide_model_add(None, incoming), mvp.ModelAddDecision.ADDED
        )
        self.assertNotEqual(existing["model_version"], incoming["model_version"])

    # {
    #   "責務": {"test_版の形式の不正を拒否する": "不正な版の形式を ValueError で拒否することを確かめる"}
    # }
    def test_版の形式の不正を拒否する(self) -> None:
        bad_versions = ["", "-1", ".1", "1..0", "1/0", "a" * 129, "版1", None]
        for version in bad_versions:
            with self.subTest(version=version), self.assertRaises(ValueError):
                mvp.validate_model_version(version)  # type: ignore[arg-type]

    # {
    #   "責務": {"test_版の形式の正しい値を受け入れる": "正しい版の形式を受け入れることを確かめる"}
    # }
    def test_版の形式の正しい値を受け入れる(self) -> None:
        for version in ["1", "1.0.0", "v2_rc-1", "a" * 128]:
            with self.subTest(version=version):
                mvp.validate_model_version(version)

    # {
    #   "責務": {"test_登録済みと_ID_版が違う時は拒否する": "登録済みと ID・版が違う入力を拒否することを確かめる"}
    # }
    def test_登録済みと_ID_版が違う時は拒否する(self) -> None:
        existing = self._manifest()
        with self.assertRaises(ValueError):
            mvp.decide_model_add(existing, self._manifest(model_id="other.id"))
        with self.assertRaises(ValueError):
            mvp.decide_model_add(existing, self._manifest(model_version="2.0.0"))

    # {
    #   "責務": {"test_model_id_が空か無い時は拒否する": "model_id が空か無い入力を拒否することを確かめる"}
    # }
    def test_model_id_が空か無い時は拒否する(self) -> None:
        with self.assertRaises(ValueError):
            mvp.decide_model_add(None, self._manifest(model_id=""))
        incoming = self._manifest()
        del incoming["model_id"]
        with self.assertRaises(ValueError):
            mvp.decide_model_add(None, incoming)


if __name__ == "__main__":
    unittest.main()
