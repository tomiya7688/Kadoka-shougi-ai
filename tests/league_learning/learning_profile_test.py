"""learning_profile.py の検査と CLI を検査する unittest。"""

from __future__ import annotations

import contextlib
import copy
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/league_learning を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))

import learning_profile  # noqa: E402


# {
#   "責務": {"run_cli": "CLI を引数で実行し、終了コードと標準出力・標準エラーを返す"},
#   "処理": ["main を呼び、標準出力と標準エラーを捕まえる"],
#   "引数": {"argv": "main に渡す引数の配列"},
#   "戻り値": {"code": "終了コード", "out": "標準出力", "err": "標準エラー"},
#   "副作用": {}
# }
def run_cli(argv: list[str]) -> tuple[int, str, str]:
    out = io.StringIO()
    err = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        code = learning_profile.main(argv)
    return code, out.getvalue(), err.getvalue()


# {
#   "責務": {"complete_profile": "検査に合格する完全な学習プロファイルの例を作る"},
#   "処理": ["全ての必須項目を埋めた辞書を返す"],
#   "引数": {},
#   "戻り値": {"profile": "完全な学習プロファイル"},
#   "エラー": {}
# }
def complete_profile() -> dict:
    return {
        "ai_id": "example-ai",
        "purpose": "テスト用の AI",
        "target_metric": "win_rate",
        "comparison": {"opponents": ["baseline-ai"], "conditions": "同一の対局設定で未学習と比べる"},
        "adoption": {"metric": "win_rate", "min_gain": 0.02, "min_games": 100},
        "data": {"source": "league games.jsonl", "holdout": "学習に使わない直近の対局"},
        "learner": {"kind": "gradient"},
    }


# {
#   "責務": {"LearningProfileTest": "validate_profile の判定と CLI の終了コードを検査する"},
#   "処理": ["完全な例の合格を確かめる", "各必須項目の欠落・不正を確かめる", "CLI の終了コードを確かめる"],
#   "エラー": {}
# }
class LearningProfileTest(unittest.TestCase):
    def assert_invalid_with(self, profile: dict, fragment: str) -> None:
        reasons = learning_profile.validate_profile(profile)
        self.assertTrue(reasons, "不備が検出されるべきです")
        self.assertTrue(
            any(fragment in reason for reason in reasons),
            f"{fragment} を含む理由がありません: {reasons}",
        )

    def test_complete_profile_passes(self):
        self.assertEqual(learning_profile.validate_profile(complete_profile()), [])

    def test_any_nonempty_learner_kind_passes(self):
        profile = complete_profile()
        profile["learner"] = {"kind": "some-trainer-v9"}
        self.assertEqual(learning_profile.validate_profile(profile), [])

    def test_learner_none_passes(self):
        profile = complete_profile()
        profile["learner"] = {"kind": "none"}
        self.assertEqual(learning_profile.validate_profile(profile), [])

    def test_learner_undecided_is_invalid(self):
        profile = complete_profile()
        profile["learner"] = {"kind": "undecided"}
        self.assert_invalid_with(profile, "learner.kind")

    def test_learner_empty_is_invalid(self):
        profile = complete_profile()
        profile["learner"] = {"kind": ""}
        self.assert_invalid_with(profile, "learner.kind")

    def test_learner_blank_is_invalid(self):
        profile = complete_profile()
        profile["learner"] = {"kind": "   "}
        self.assert_invalid_with(profile, "learner.kind")

    def test_unknown_target_metric_is_invalid(self):
        profile = complete_profile()
        profile["target_metric"] = "unknown_metric"
        profile["adoption"]["metric"] = "unknown_metric"
        self.assert_invalid_with(profile, "target_metric")

    def test_adoption_metric_mismatch_is_invalid(self):
        profile = complete_profile()
        profile["adoption"]["metric"] = "time_forfeit_rate"
        self.assert_invalid_with(profile, "adoption.metric")

    def test_negative_min_gain_is_invalid(self):
        profile = complete_profile()
        profile["adoption"]["min_gain"] = -0.1
        self.assert_invalid_with(profile, "adoption.min_gain")

    def test_zero_min_gain_passes(self):
        profile = complete_profile()
        profile["adoption"]["min_gain"] = 0
        self.assertEqual(learning_profile.validate_profile(profile), [])

    def test_zero_min_games_is_invalid(self):
        profile = complete_profile()
        profile["adoption"]["min_games"] = 0
        self.assert_invalid_with(profile, "adoption.min_games")

    def test_bool_min_games_is_invalid(self):
        profile = complete_profile()
        profile["adoption"]["min_games"] = True
        self.assert_invalid_with(profile, "adoption.min_games")

    def test_missing_top_level_fields_are_invalid(self):
        for key in ("ai_id", "purpose", "target_metric", "comparison", "adoption", "data", "learner"):
            with self.subTest(key=key):
                profile = complete_profile()
                del profile[key]
                reasons = learning_profile.validate_profile(profile)
                self.assertTrue(any(key in reason for reason in reasons), reasons)

    def test_missing_nested_fields_are_invalid(self):
        cases = {
            "comparison.opponents": ("comparison", "opponents"),
            "comparison.conditions": ("comparison", "conditions"),
            "adoption.metric": ("adoption", "metric"),
            "adoption.min_gain": ("adoption", "min_gain"),
            "adoption.min_games": ("adoption", "min_games"),
            "data.source": ("data", "source"),
            "data.holdout": ("data", "holdout"),
            "learner.kind": ("learner", "kind"),
        }
        for label, (section, key) in cases.items():
            with self.subTest(field=label):
                profile = complete_profile()
                del profile[section][key]
                self.assert_invalid_with(profile, label)

    def test_empty_opponents_is_invalid(self):
        profile = complete_profile()
        profile["comparison"]["opponents"] = []
        self.assert_invalid_with(profile, "comparison.opponents")

    def test_empty_ai_id_is_invalid(self):
        profile = complete_profile()
        profile["ai_id"] = ""
        self.assert_invalid_with(profile, "ai_id")

    def test_unknown_extra_keys_are_allowed(self):
        profile = complete_profile()
        profile["future_field"] = {"anything": 1}
        self.assertEqual(learning_profile.validate_profile(profile), [])

    def test_non_object_profile_is_invalid(self):
        self.assertTrue(learning_profile.validate_profile([]))

    def test_input_is_not_modified(self):
        profile = complete_profile()
        before = copy.deepcopy(profile)
        learning_profile.validate_profile(profile)
        self.assertEqual(profile, before)

    def test_cli_exit_codes(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            good = folder / "good.json"
            good.write_text(json.dumps(complete_profile(), ensure_ascii=False), encoding="utf-8")
            code, out, err = run_cli(["--profile", str(good)])
            self.assertEqual(code, 0)
            self.assertEqual(out.strip(), "OK")
            self.assertEqual(err, "")

            undecided = complete_profile()
            undecided["learner"] = {"kind": "undecided"}
            bad = folder / "bad.json"
            bad.write_text(json.dumps(undecided, ensure_ascii=False), encoding="utf-8")
            code, out, err = run_cli(["--profile", str(bad)])
            self.assertEqual(code, 1)
            self.assertIn("learner.kind", err)
            self.assertEqual(out, "")

            broken = folder / "broken.json"
            broken.write_text("{not json", encoding="utf-8")
            code, out, err = run_cli(["--profile", str(broken)])
            self.assertEqual(code, 2)
            self.assertEqual(out, "")

            code, out, err = run_cli(["--profile", str(folder / "missing.json")])
            self.assertEqual(code, 2)

            array = folder / "array.json"
            array.write_text("[]", encoding="utf-8")
            code, out, err = run_cli(["--profile", str(array)])
            self.assertEqual(code, 2)


if __name__ == "__main__":
    unittest.main()
