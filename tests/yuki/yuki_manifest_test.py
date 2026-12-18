"""yuki_manifest.py の公式 AI manifest の作成と検査を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/yuki を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))

import yuki_manifest  # noqa: E402
from yuki_features import FEATURE_COUNT  # noqa: E402
import yuki_nnue  # noqa: E402
from yuki_manifest import ManifestError, build_manifest, validate_manifest  # noqa: E402


# {
#   "責務": {"make_weights": "一時フォルダに有効な小さい重みファイルを作る"},
#   "処理": ["F=2、H=2 の固定値の Network を保存する"],
#   "引数": {"folder": "作成先フォルダ"},
#   "戻り値": {"path": "重みファイルのパス"}
# }
def make_weights(folder: Path) -> Path:
    net = yuki_nnue.Network(
        feature_count=FEATURE_COUNT,
        hidden_size=2,
        qa=255,
        feature_weights=[[1, 2]] * FEATURE_COUNT,
        feature_bias=[0, 0],
        output_weights=[1, 1],
        output_bias=0,
    )
    path = folder / "weights.json"
    yuki_nnue.save_network(net, path)
    return path


class ManifestTest(unittest.TestCase):
    # {
    #   "責務": {"test_build_is_valid_and_hashes_weights": "作った manifest が有効で、重みの sha256 を持つことを確かめる"},
    #   "処理": ["重みを作って manifest を組む", "検査が空の問題一覧を返すことを確かめる", "sha256 が重みファイルと一致することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_build_is_valid_and_hashes_weights(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            weights = make_weights(Path(tmp))
            data = build_manifest(weights, "0.1.0")
            self.assertEqual(validate_manifest(data), [])
            self.assertEqual(data["id"], "yuki")
            self.assertEqual(data["display_name"], "雪の村の死神ユキムラ")
            self.assertEqual(data["evaluation"]["weights"]["sha256"], yuki_manifest.file_sha256(weights))

    # {
    #   "責務": {"test_validate_detects_problems": "名前・ID・未知の項目・sha256 の不備を問題として返すことを確かめる"},
    #   "処理": ["正しい manifest を壊して、問題の一覧に該当語が入ることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_validate_detects_problems(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            data = build_manifest(make_weights(Path(tmp)), "1.2.3")
        renamed = {**data, "display_name": "別の名前"}
        self.assertTrue(any("display_name" in p for p in validate_manifest(renamed)))
        extra = {**data, "unknown": 1}
        self.assertTrue(any("未知の項目 unknown" in p for p in validate_manifest(extra)))
        bad_sha = json.loads(json.dumps(data))
        bad_sha["evaluation"]["weights"]["sha256"] = "XYZ"
        self.assertTrue(any("sha256" in p for p in validate_manifest(bad_sha)))
        wrong_id = {**data, "id": "other"}
        self.assertTrue(any("id は yuki" in p for p in validate_manifest(wrong_id)))

    # {
    #   "責務": {"test_separation_and_expert_declaration": "汎用 Preset から分離され、Expert として宣言されていることを確かめる"},
    #   "処理": ["search と expert の節を確かめる", "壊した値が問題になることを確かめる", "特徴数の違う重みを拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_separation_and_expert_declaration(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            data = build_manifest(make_weights(Path(tmp)), "0.1.0")
            self.assertEqual(data["search"]["component"], "kadoka.yuki_search")
            self.assertIs(data["search"]["generic_preset_dependency"], False)
            self.assertEqual(data["expert"]["spec_issue"], 443)
            bad = json.loads(json.dumps(data))
            bad["search"]["generic_preset_dependency"] = True
            bad["expert"]["cancelable"] = False
            problems = validate_manifest(bad)
            self.assertTrue(any("generic_preset_dependency" in p for p in problems))
            self.assertTrue(any("expert.cancelable" in p for p in problems))
            small = Path(tmp) / "small.json"
            yuki_nnue.save_network(yuki_nnue.Network(feature_count=2, hidden_size=1, qa=10, feature_weights=[[1], [1]], feature_bias=[0], output_weights=[1], output_bias=0), small)
            with self.assertRaises(ManifestError):
                build_manifest(small, "0.1.0")

    # {
    #   "責務": {"test_build_rejects_bad_version": "版の形式が不正なら作成を拒否することを確かめる"},
    #   "処理": ["version を 1.0 にして作成を試す"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_build_rejects_bad_version(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            weights = make_weights(Path(tmp))
            with self.assertRaises(ManifestError):
                build_manifest(weights, "1.0")

    # {
    #   "責務": {"test_cli_build_and_check": "CLI の build と check の終了コードを確かめる"},
    #   "処理": ["build で manifest を書く", "check が 0 を返すこと、壊した manifest が 3 を返すことを確かめる", "既存の出力先を拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_cli_build_and_check(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            weights = make_weights(folder)
            out = folder / "manifest.json"
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(yuki_manifest.main(["build", "--weights", str(weights), "--version", "0.1.0", "--out", str(out)]), 0)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(yuki_manifest.main(["check", "--manifest", str(out)]), 0)
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(yuki_manifest.main(["build", "--weights", str(weights), "--version", "0.1.0", "--out", str(out)]), 3)
            broken = folder / "broken.json"
            broken.write_text(json.dumps({"schema": "x"}), encoding="utf-8")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(yuki_manifest.main(["check", "--manifest", str(broken)]), 3)


if __name__ == "__main__":
    unittest.main()
