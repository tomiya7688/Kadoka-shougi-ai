"""番犬ヌーヌーの Package（package.py）の I/F・検査・保存と、版の運用判定の接続を確かめる（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import model_version_policy as mvp  # noqa: E402
import package as pkg  # noqa: E402


# {
#   "責務": {"PackageTest": "BankenNunuPackage の検査・保存と、model-add の版の判定への接続を確かめる"},
#   "処理": ["機械 ID・必須節・版の検査を確かめる", "保存の決定性と書込み拒否を確かめる", "artifact_sha256 による版の判定を確かめる"],
#   "補足": ["期待値は手計算で書く", "節の中身はダミーの値にする（ゲーム非依存の確認。#515）"]
# }
class PackageTest(unittest.TestCase):
    # {
    #   "責務": {"_sections": "PACKAGE_SECTIONS の全節を持つダミーの節の辞書を作る"},
    #   "処理": ["節名ごとに空でない辞書を入れる"],
    #   "戻り値": "節名から内容への辞書"
    # }
    def _sections(self, tag: str = "a") -> dict[str, object]:
        return {name: {"tag": tag, "name": name} for name in pkg.PACKAGE_SECTIONS}

    # {
    #   "責務": {"_manifest_from_package": "パッケージから model-add の登録内容（ダミー項目を含む）を作る"},
    #   "処理": ["パッケージ JSON の SHA-256 を artifact_sha256 にする", "model_id は機械 ID にする"],
    #   "引数": {"package": "検査済みのパッケージ", "version": "model_version"},
    #   "戻り値": "登録内容の辞書"
    # }
    def _manifest_from_package(
        self, package: dict[str, object], version: str
    ) -> dict[str, str]:
        digest = hashlib.sha256(pkg.dump_package(package).encode("utf-8")).hexdigest()
        return {
            "model_id": pkg.MACHINE_ID,
            "model_version": version,
            "artifact_sha256": digest,
        }

    # {
    #   "責務": {"test_machine_id_and_sections": "機械 ID・版・必須節の検査を確かめる"},
    #   "処理": ["正しいパッケージに問題が無いことを確かめる", "機械 ID の誤りを検出することを確かめる", "欠けた節を検出することを確かめる"]
    # }
    def test_machine_id_and_sections(self) -> None:
        good = pkg.build_package(self._sections())
        self.assertEqual(good["machine_id"], "kadoka.shogi.banken_nunu")
        self.assertEqual(good["schema_version"], 1)
        self.assertEqual(pkg.validate_package(good), [])
        wrong_id = dict(good, machine_id="other.id")
        self.assertTrue(any("machine_id" in p for p in pkg.validate_package(wrong_id)))
        missing = {k: v for k, v in good.items() if k != "evaluation"}
        self.assertTrue(any("evaluation" in p for p in pkg.validate_package(missing)))

    # {
    #   "責務": {"test_build_rejects_missing_section": "必須節が不足する時に build_package が拒否することを確かめる"},
    #   "処理": ["節を1つ欠いて build_package を呼ぶ", "ValueError になることを確かめる"],
    #   "エラー": {"AssertionError": "拒否されない時"}
    # }
    def test_build_rejects_missing_section(self) -> None:
        sections = self._sections()
        del sections["fallback"]
        with self.assertRaises(ValueError):
            pkg.build_package(sections)

    # {
    #   "責務": {"test_dump_is_deterministic": "キー順に依存しない決定的な JSON になることを確かめる"},
    #   "処理": ["同じ内容でキー順を変えた辞書を比べる", "末尾が改行であることを確かめる"]
    # }
    def test_dump_is_deterministic(self) -> None:
        a = pkg.build_package(self._sections())
        b = dict(reversed(list(a.items())))
        self.assertEqual(pkg.dump_package(a), pkg.dump_package(b))
        self.assertTrue(pkg.dump_package(a).endswith("\n"))

    # {
    #   "責務": {"test_write_and_refuse_invalid": "正しいパッケージを書き、不正なものは書かないことを確かめる"},
    #   "処理": ["正しいパッケージを一時ディレクトリへ書き、読み直して一致を確かめる", "不正なパッケージでは例外になり、ファイルが作られないことを確かめる"],
    #   "副作用": {"一時ディレクトリ": "テストの中で作り、終了時に消える"}
    # }
    def test_write_and_refuse_invalid(self) -> None:
        package = pkg.build_package(self._sections())
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "package.json"
            pkg.write_package(package, path)
            self.assertEqual(
                path.read_text(encoding="utf-8"), pkg.dump_package(package)
            )
            bad_path = Path(tmp) / "bad.json"
            with self.assertRaises(ValueError):
                pkg.write_package(dict(package, machine_id="other.id"), bad_path)
            self.assertFalse(bad_path.exists())

    # {
    #   "責務": {"test_version_policy_on_package": "同じ版で中身が違えば conflict、版を上げれば added になることを確かめる"},
    #   "処理": ["同じ内容の再登録が exists になることを確かめる", "同じ版で節の中身が違えば conflict になることを確かめる", "版を上げれば added になることを確かめる"]
    # }
    def test_version_policy_on_package(self) -> None:
        first = pkg.build_package(self._sections("a"))
        second = pkg.build_package(self._sections("b"))
        registered = self._manifest_from_package(first, "1.0.0")
        self.assertEqual(
            mvp.decide_model_add(None, registered), mvp.ModelAddDecision.ADDED
        )
        self.assertEqual(
            mvp.decide_model_add(
                registered, self._manifest_from_package(first, "1.0.0")
            ),
            mvp.ModelAddDecision.EXISTS,
        )
        self.assertEqual(
            mvp.decide_model_add(
                registered, self._manifest_from_package(second, "1.0.0")
            ),
            mvp.ModelAddDecision.CONFLICT,
        )
        # 版を上げた登録は、同じ版の登録済みが無いので added になる（呼び出し側が版を上げる）。
        self.assertEqual(
            mvp.decide_model_add(None, self._manifest_from_package(second, "1.0.1")),
            mvp.ModelAddDecision.ADDED,
        )


if __name__ == "__main__":
    unittest.main()
