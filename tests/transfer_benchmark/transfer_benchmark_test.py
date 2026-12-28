"""transfer_benchmark.py の manifest・結果・review 記録の検査を行う unittest。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/transfer_benchmark を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "transfer_benchmark"))

import transfer_benchmark as tb  # noqa: E402

EXAMPLE_PATH = REPO_ROOT / "tools" / "transfer_benchmark" / "examples" / "alpha_beta_othello_manifest.json"


# {
#   "責務": {"example_manifest": "例の manifest を新しい辞書として読む"},
#   "処理": ["例のファイルを読む", "辞書として返す"],
#   "引数": {},
#   "戻り値": {"manifest": "例の manifest の辞書"},
#   "エラー": {}
# }
def example_manifest() -> dict:
    return json.loads(EXAMPLE_PATH.read_text(encoding="utf-8"))


# {
#   "責務": {"make_result": "manifest から、全 seed が完了した結果を組み立てる"},
#   "処理": ["seed ごとに腕の結果を作る", "summary を runs から計算して入れる"],
#   "引数": {"manifest": "元になる manifest", "baseline_value": "baseline の値", "technique_value": "technique の値"},
#   "戻り値": {"result": "結果の辞書"},
#   "エラー": {}
# }
def make_result(manifest: dict, baseline_value: float = 0.5, technique_value: float = 0.6) -> dict:
    runs = []
    for seed in manifest["seeds"]:
        runs.append(
            {
                "seed": seed,
                "baseline": {"status": "ok", "value": baseline_value, "budget_used": 100, "error": None},
                "technique": {"status": "ok", "value": technique_value, "budget_used": 100, "error": None},
            }
        )
    delta = technique_value - baseline_value
    return {
        "format": tb.FORMAT_RESULT,
        "experiment_id": manifest["experiment_id"],
        "manifest_sha256": tb.canonical_sha256(manifest),
        "game_id": manifest["game_id"],
        "technique": manifest["technique"],
        "code_revision": manifest["code_revision"],
        "runs": runs,
        "summary": {
            "comparison_scope": tb.COMPARISON_SCOPE,
            "n_seeds": len(runs),
            "n_complete": len(runs),
            "n_failed": 0,
            "mean_delta": delta,
        },
    }


# {
#   "責務": {"make_review": "結果と manifest に紐付いた review 記録の辞書を組み立てる"},
#   "処理": ["manifest と結果のハッシュを入れる", "判断と文章の項目を入れる"],
#   "引数": {"manifest": "紐付け先の manifest", "result": "紐付け先の結果", "decision": "adopt・reject・hold のいずれか"},
#   "戻り値": {"review": "review 記録の辞書"},
#   "エラー": {}
# }
def make_review(manifest: dict, result: dict, decision: str = "hold") -> dict:
    return {
        "format": tb.FORMAT_REVIEW,
        "review_issue": "#77",
        "experiment_id": manifest["experiment_id"],
        "manifest_sha256": tb.canonical_sha256(manifest),
        "result_sha256": tb.canonical_sha256(result),
        "technique": manifest["technique"],
        "source_game": "shogi",
        "target_game": manifest["game_id"],
        "applicability": "Othello の探索に適用可能",
        "expected_benefit": "同じ深さでの探索量の削減",
        "cost": "局面評価の追加はなし",
        "game_specific_constraints": "合法手生成は Othello 側の規則に従う",
        "license": "自作コードのため確認済み",
        "decision": decision,
        "reason": "実験結果の差分が seed ごとに一貫しているか確認するまで保留",
    }


# {
#   "責務": {"ManifestTest": "manifest の検査を確かめる"}
# }
class ManifestTest(unittest.TestCase):
    # {
    #   "責務": {"test_example_manifest_is_valid": "例の manifest が検査に通ることを確かめる"},
    #   "処理": ["例を読む", "validate_manifest を呼ぶ"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_example_manifest_is_valid(self):
        tb.validate_manifest(example_manifest())

    # {
    #   "責務": {"test_hash_is_stable_for_key_order": "同じ内容なら、キーの順が違っても同じハッシュになることを確かめる"},
    #   "処理": ["キーの順を逆にした辞書を作る", "両方のハッシュを比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_hash_is_stable_for_key_order(self):
        manifest = example_manifest()
        reordered = dict(reversed(list(manifest.items())))
        self.assertEqual(tb.canonical_sha256(manifest), tb.canonical_sha256(reordered))

    # {
    #   "責務": {"test_hash_changes_with_seed": "seed が変わると、ハッシュも変わることを確かめる"},
    #   "処理": ["seed を1つ変える", "ハッシュが違うことを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_hash_changes_with_seed(self):
        manifest = example_manifest()
        changed = copy.deepcopy(manifest)
        changed["seeds"][0] = 99
        self.assertNotEqual(tb.canonical_sha256(manifest), tb.canonical_sha256(changed))

    # {
    #   "責務": {"test_too_few_seeds_is_rejected": "評価 seed が下限より少ないと拒否されることを確かめる"},
    #   "処理": ["seed を下限より1つ少なくする", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_too_few_seeds_is_rejected(self):
        manifest = example_manifest()
        manifest["seeds"] = manifest["seeds"][: tb.MIN_SEEDS - 1]
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_positions_must_be_fixed_and_unique": "固定局面が空・重複・非文字列の manifest を拒否することを確かめる"},
    #   "処理": ["positions を不正な値にする", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_positions_must_be_fixed_and_unique(self):
        for positions in ([], ["a", "a"], [1], "a"):
            manifest = example_manifest()
            manifest["positions"] = positions
            with self.subTest(positions=positions), self.assertRaises(tb.TransferBenchmarkError):
                tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_unknown_budget_unit_is_rejected": "許されない計算量の単位を拒否することを確かめる"},
    #   "処理": ["unit を未許可の値にする", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_unknown_budget_unit_is_rejected(self):
        manifest = example_manifest()
        manifest["compute_budget"]["unit"] = "seconds"
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_learning_seeds_must_not_overlap": "学習 seed と評価 seed が重なる manifest を拒否することを確かめる"},
    #   "処理": ["学習を必要にして、学習 seed に評価 seed を入れる", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_learning_seeds_must_not_overlap(self):
        manifest = example_manifest()
        manifest["learning"] = {
            "training_required": True,
            "training_seeds": [manifest["seeds"][0]],
            "training_budget": {"unit": "playouts", "limit": 1000},
            "checkpoint_id": "td_value_0001",
            "data_sources": ["league_self_play"],
        }
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_learning_manifest_with_separate_seeds_is_valid": "学習と評価の seed を分けた学習あり manifest が通ることを確かめる"},
    #   "処理": ["学習 seed を評価 seed と別にする", "validate_manifest が通ることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_learning_manifest_with_separate_seeds_is_valid(self):
        manifest = example_manifest()
        manifest["learning"] = {
            "training_required": True,
            "training_seeds": [101, 102],
            "training_budget": {"unit": "playouts", "limit": 1000},
            "checkpoint_id": "td_value_0001",
            "data_sources": ["league_self_play"],
        }
        tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_learning_items_without_learning_are_rejected": "学習を使わないのに学習の項目がある manifest を拒否することを確かめる"},
    #   "処理": ["training_required を false のままにして checkpoint_id を入れる", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_learning_items_without_learning_are_rejected(self):
        manifest = example_manifest()
        manifest["learning"]["checkpoint_id"] = "td_value_0001"
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_cross_game_rating_key_is_rejected": "ゲーム間で直接比べる項目を置くと拒否されることを確かめる"},
    #   "処理": ["トップレベルに rating を追加する", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cross_game_rating_key_is_rejected(self):
        manifest = example_manifest()
        manifest["rating"] = 1500
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)

    # {
    #   "責務": {"test_failure_policy_must_keep_failed": "失敗した移植を捨てる設定を拒否することを確かめる"},
    #   "処理": ["failure_policy を別の値にする", "validate_manifest が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_failure_policy_must_keep_failed(self):
        manifest = example_manifest()
        manifest["failure_policy"] = "drop_failed"
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_manifest(manifest)


# {
#   "責務": {"ResultTest": "結果の検査と manifest との照合を確かめる"}
# }
class ResultTest(unittest.TestCase):
    # {
    #   "責務": {"test_complete_result_matches_manifest": "全 seed が完了した結果が manifest と照合できることを確かめる"},
    #   "処理": ["例の manifest から結果を作る", "validate_result を manifest 付きで呼ぶ"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_complete_result_matches_manifest(self):
        manifest = example_manifest()
        tb.validate_result(make_result(manifest), manifest)

    # {
    #   "責務": {"test_failed_seed_is_kept_and_counted": "失敗した seed も結果に残り、件数が数えられることを確かめる"},
    #   "処理": ["1 seed の technique を failed にする", "summary の件数と mean_delta を直す", "validate_result が通ることを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_failed_seed_is_kept_and_counted(self):
        manifest = example_manifest()
        result = make_result(manifest)
        result["runs"][0]["technique"] = {"status": "failed", "value": None, "budget_used": 0, "error": "crash"}
        result["summary"]["n_complete"] = len(manifest["seeds"]) - 1
        result["summary"]["n_failed"] = 1
        # 完了した seed の差分は全部 0.6 - 0.5 なので、平均も同じ値になる。
        result["summary"]["mean_delta"] = 0.6 - 0.5
        tb.validate_result(result, manifest)

    # {
    #   "責務": {"test_missing_seed_is_rejected": "manifest の seed が欠けた結果を拒否することを確かめる"},
    #   "処理": ["runs から1 seed を削る", "validate_result が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_missing_seed_is_rejected(self):
        manifest = example_manifest()
        result = make_result(manifest)
        result["runs"].pop()
        result["summary"]["n_seeds"] = len(result["runs"])
        result["summary"]["n_complete"] = len(result["runs"])
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_result(result, manifest)

    # {
    #   "責務": {"test_budget_over_limit_is_rejected": "計算量の上限を超えた腕を拒否することを確かめる"},
    #   "処理": ["budget_used を上限より大きくする", "validate_result が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_budget_over_limit_is_rejected(self):
        manifest = example_manifest()
        result = make_result(manifest)
        result["runs"][0]["technique"]["budget_used"] = manifest["compute_budget"]["limit"] + 1
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_result(result, manifest)

    # {
    #   "責務": {"test_summary_mismatch_is_rejected": "summary の差分が runs と合わないと拒否することを確かめる"},
    #   "処理": ["mean_delta を書き換える", "validate_result が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_summary_mismatch_is_rejected(self):
        manifest = example_manifest()
        result = make_result(manifest)
        result["summary"]["mean_delta"] = 0.9
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_result(result, manifest)

    # {
    #   "責務": {"test_result_from_other_manifest_is_rejected": "別の設定から作った結果を拒否することを確かめる"},
    #   "処理": ["seed を変えた manifest を作る", "元の manifest と照合して失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_result_from_other_manifest_is_rejected(self):
        manifest = example_manifest()
        other = copy.deepcopy(manifest)
        other["seeds"] = [11, 12, 13, 14, 15]
        result = make_result(other)
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_result(result, manifest)


# {
#   "責務": {"ReviewTest": "#77 の review 記録の検査と紐付けを確かめる"}
# }
class ReviewTest(unittest.TestCase):
    # {
    #   "責務": {"test_review_is_linked_to_manifest_and_result": "review が manifest と結果の両方に紐付くことを確かめる"},
    #   "処理": ["例の manifest と結果から review を作る", "validate_review を両方付きで呼ぶ"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_is_linked_to_manifest_and_result(self):
        manifest = example_manifest()
        result = make_result(manifest)
        tb.validate_review(make_review(manifest, result), manifest, result)

    # {
    #   "責務": {"test_review_with_same_source_and_target_is_rejected": "同じゲーム間の review を横展開の記録として拒否することを確かめる"},
    #   "処理": ["source_game を target_game と同じにする", "validate_review が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_with_same_source_and_target_is_rejected(self):
        manifest = example_manifest()
        review = make_review(manifest, make_result(manifest))
        review["source_game"] = "othello"
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_review(review)

    # {
    #   "責務": {"test_review_decision_must_be_known": "採否の区分が決まった語以外だと拒否することを確かめる"},
    #   "処理": ["decision を未許可の値にする", "validate_review が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_decision_must_be_known(self):
        manifest = example_manifest()
        review = make_review(manifest, make_result(manifest))
        review["decision"] = "approved"
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_review(review)

    # {
    #   "責務": {"test_review_with_other_result_is_rejected": "別の結果に紐付いた review を拒否することを確かめる"},
    #   "処理": ["review の result_sha256 を別の値にする", "validate_review を結果付きで呼んで失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_with_other_result_is_rejected(self):
        manifest = example_manifest()
        result = make_result(manifest)
        review = make_review(manifest, result)
        other_result = make_result(manifest, technique_value=0.7)
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_review(review, manifest, other_result)


    # {
    #   "責務": {"test_review_cannot_adopt_without_completed_seed": "全 seed が失敗した結果に adopt を付けられないことを確かめる"},
    #   "処理": ["全 seed の technique を failed にする", "hold は通り、adopt は失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_cannot_adopt_without_completed_seed(self):
        manifest = example_manifest()
        result = make_result(manifest)
        for run in result["runs"]:
            run["technique"] = {"status": "failed", "value": None, "budget_used": 0, "error": "crash"}
        result["summary"].update(n_complete=0, n_failed=len(result["runs"]), mean_delta=None)
        tb.validate_review(make_review(manifest, result, "hold"), manifest, result)
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_review(make_review(manifest, result, "adopt"), manifest, result)

    # {
    #   "責務": {"test_review_with_broken_result_is_rejected": "ハッシュが一致しても、壊れた結果に紐付く review を拒否することを確かめる"},
    #   "処理": ["summary の平均を壊した結果から review を作る", "validate_review が失敗することを見る"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_review_with_broken_result_is_rejected(self):
        manifest = example_manifest()
        result = make_result(manifest)
        result["summary"]["mean_delta"] = 0.9
        with self.assertRaises(tb.TransferBenchmarkError):
            tb.validate_review(make_review(manifest, result), manifest, result)


# {
#   "責務": {"CliTest": "CLI の終了コードと出力を確かめる"}
# }
class CliTest(unittest.TestCase):
    # {
    #   "責務": {"test_cli_returns_zero_for_valid_and_one_for_invalid": "CLI が正しい入力で0、誤った入力で1を返すことを確かめる"},
    #   "処理": ["一時フォルダに例と壊れた manifest を書く", "main を呼んで終了コードを比べる", "標準出力を捨てる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_returns_zero_for_valid_and_one_for_invalid(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            broken = folder / "broken.json"
            broken.write_text('{"format": "kadoka.transfer_experiment.v1", "rating": NaN}', encoding="utf-8")
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(tb.main(["validate-manifest", str(EXAMPLE_PATH)]), 0)
                self.assertEqual(tb.main(["validate-manifest", str(broken)]), 1)

    # {
    #   "責務": {"test_cli_hash_prints_canonical_hash": "hash 副コマンドが正規化ハッシュと一致する値を出すことを確かめる"},
    #   "処理": ["hash 副コマンドを実行する", "標準出力を取り出して canonical_sha256 と比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_hash_prints_canonical_hash(self):
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            self.assertEqual(tb.main(["hash", str(EXAMPLE_PATH)]), 0)
        self.assertEqual(buffer.getvalue().strip(), tb.canonical_sha256(example_manifest()))


if __name__ == "__main__":
    unittest.main()
