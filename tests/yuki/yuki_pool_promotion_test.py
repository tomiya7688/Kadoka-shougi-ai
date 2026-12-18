"""yuki_pool.py（AI Pool 登録）と yuki_promotion.py（採用判定への接続）を確かめる unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/yuki と tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "yuki"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import yuki_pool  # noqa: E402
import yuki_promotion  # noqa: E402
from yuki_features import FEATURE_COUNT  # noqa: E402
from yuki_manifest import build_manifest  # noqa: E402
from yuki_pool import PoolError  # noqa: E402
from yuki_nnue import Network, save_network  # noqa: E402


# {
#   "責務": {"make_weights": "一時フォルダに別内容の重みファイルを作る"},
#   "処理": ["バイアスの値を変えた Network を保存する"],
#   "引数": {"folder": "作成先フォルダ", "bias": "隠れ層バイアスの値"},
#   "戻り値": {"path": "重みファイルのパス"}
# }
def make_weights(folder: Path, bias: int, name: str = "weights.json") -> Path:
    net = Network(
        feature_count=FEATURE_COUNT,
        hidden_size=2,
        qa=255,
        feature_weights=[[1, 2]] * FEATURE_COUNT,
        feature_bias=[bias, bias],
        output_weights=[1, 1],
        output_bias=0,
    )
    path = folder / name
    save_network(net, path)
    return path


# {
#   "責務": {"write_case": "採用判定の入力になる summary.json と games.jsonl を書く"},
#   "処理": ["局の結果から a_win を数える", "games.jsonl を1局1行で書く", "summary.json を書く"],
#   "引数": {"folder": "書き出し先", "results": "a_win か b_win の結果の一覧"},
#   "戻り値": {"summary_path": "summary.json のパス"}
# }
def write_case(folder: Path, results: list[str]) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    rows = [{"game": i, "result": r, "reason": "checkmate"} for i, r in enumerate(results)]
    (folder / "games.jsonl").write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
    summary = {"games": len(results), "a_win": results.count("a_win"), "b_win": results.count("b_win"), "draw": 0}
    summary_path = folder / "summary.json"
    summary_path.write_text(json.dumps(summary), encoding="utf-8")
    return summary_path


class PoolTest(unittest.TestCase):
    # {
    #   "責務": {"test_register_replaces_same_id": "同じ id の登録を置き換え、別ファイルの重みは拒否することを確かめる"},
    #   "処理": ["manifest と重みを作って登録を2回行う", "登録簿に1件だけ残ることを確かめる", "sha256 が違う重みを拒否することを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_register_replaces_same_id(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            weights = make_weights(folder, 0)
            manifest_path = folder / "manifest.json"
            manifest_path.write_text(json.dumps(build_manifest(weights, "0.1.0")), encoding="utf-8")
            registry = folder / "pool.json"
            entry = yuki_pool.build_entry(manifest_path, weights)
            self.assertEqual(entry["status"], "registered")
            yuki_pool.register(registry, entry)
            data = yuki_pool.register(registry, entry)
            self.assertEqual(len(data["entries"]), 1)
            self.assertEqual(json.loads(registry.read_text(encoding="utf-8"))["entries"][0]["id"], "yuki")
            other = make_weights(folder, 9, "other.json")
            with self.assertRaises(PoolError):
                yuki_pool.build_entry(manifest_path, other)

    # {
    #   "責務": {"test_register_rejects_foreign_registry": "形式の違う登録先ファイルを上書きしないことを確かめる"},
    #   "処理": ["別形式の JSON を登録先に置く", "登録が拒否されることを確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_register_rejects_foreign_registry(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            weights = make_weights(folder, 0)
            manifest_path = folder / "manifest.json"
            manifest_path.write_text(json.dumps(build_manifest(weights, "0.1.0")), encoding="utf-8")
            registry = folder / "pool.json"
            registry.write_text('{"schema": "other"}', encoding="utf-8")
            with self.assertRaises(PoolError):
                yuki_pool.register(registry, yuki_pool.build_entry(manifest_path, weights))


class PromotionTest(unittest.TestCase):
    # {
    #   "責務": {"test_promotion_adopt_reject_undetermined": "採用・戻し・判定不能の終了コードが採用判定と同じになることを確かめる"},
    #   "処理": ["勝率が上がる対局結果で採用(0)を確かめる", "下がる結果で戻し(1)を確かめる", "局数不足で判定不能(2)を確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_promotion_adopt_reject_undetermined(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            weights = make_weights(folder, 0)
            manifest_path = folder / "manifest.json"
            manifest_path.write_text(json.dumps(build_manifest(weights, "0.1.0")), encoding="utf-8")
            before = write_case(folder / "before", ["a_win", "b_win", "b_win", "b_win"])
            after = write_case(folder / "after", ["a_win", "a_win", "a_win", "b_win"])
            base = ["--manifest", str(manifest_path), "--metric", "win_rate", "--min-gain", "0.1", "--min-games", "4"]
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(yuki_promotion.main(["--before", str(before), "--after", str(after), *base]), 0)
                self.assertEqual(yuki_promotion.main(["--before", str(after), "--after", str(before), *base]), 1)
                self.assertEqual(
                    yuki_promotion.main(["--before", str(before), "--after", str(after), *base[:-1], "9"]),
                    2,
                )

    # {
    #   "責務": {"test_promotion_rejects_other_manifest": "ユキムラ以外の manifest では判定を始めないことを確かめる"},
    #   "処理": ["id を書き換えた manifest で呼ぶ", "終了コード 3 を確かめる"],
    #   "引数": {}, "戻り値": {"none": "なし"}
    # }
    def test_promotion_rejects_other_manifest(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            weights = make_weights(folder, 0)
            data = build_manifest(weights, "0.1.0")
            data["id"] = "other"
            manifest_path = folder / "manifest.json"
            manifest_path.write_text(json.dumps(data), encoding="utf-8")
            before = write_case(folder / "before", ["a_win"])
            with contextlib.redirect_stderr(io.StringIO()):
                code = yuki_promotion.main(
                    ["--manifest", str(manifest_path), "--before", str(before), "--after", str(before),
                     "--metric", "win_rate", "--min-gain", "0", "--min-games", "1"]
                )
            self.assertEqual(code, 3)


if __name__ == "__main__":
    unittest.main()
