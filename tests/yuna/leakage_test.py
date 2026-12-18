"""漏洩検査（future・hidden・teacher・metadata・キャッシュ）の検査（Issue #316）。"""

from __future__ import annotations

import unittest

import numpy as np

from support import make_sample  # noqa: E402
from privileged_distill.firewall import StudentOutput  # noqa: E402
from privileged_distill.leakage import all_passed, check_static_visibility, invariance_check, make_pipeline, metadata_swap_check, run_leakage_ci  # noqa: E402
from yuna.config import yuna_schema  # noqa: E402


# {
#   "責務": {"clean_student": "DeployInput の policy だけを使う生徒（漏洩なし）"},
#   "処理": ["board_planes の和から方策を作る"],
#   "引数": {"deploy_input": "生徒入力"},
#   "戻り値": {"out": "StudentOutput"}
# }
def clean_student(deploy_input):
    x = deploy_input.value("board_planes").sum()
    p = np.full(5, 0.2)
    p[int(abs(x) * 10) % 5] += 0.2
    p = p / p.sum()
    return StudentOutput(p, float(np.tanh(x)), 0.1, float(-(p * np.log(p)).sum()))


class LeakageTest(unittest.TestCase):
    # {
    #   "責務": {"test_clean_pipeline_passes_all": "漏洩の無い生徒が全検査に合格することを確かめる"},
    #   "処理": ["サンプルを作り、run_leakage_ci の全結果が合格することを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_clean_pipeline_passes_all(self):
        rng = np.random.default_rng(0)
        samples = []
        metas = []
        for _ in range(5):
            s = make_sample(rng)
            samples.append({**s.deploy, **s.privileged})
            metas.append(s.metadata)
        results = run_leakage_ci(clean_student, yuna_schema(), samples, metadata_samples=metas)
        self.assertTrue(all_passed(results), [r for r in results if not r.passed])
        names = {r.check for r in results}
        for required in ("hidden_information_leakage", "future_result_leakage", "teacher_only_leakage", "source_metadata_shortcut", "cache_contamination", "visibility_scan", "post_game_contamination"):
            self.assertIn(required, names)

    # {
    #   "責務": {"test_leaky_pipeline_is_detected": "特権の値を読んでしまう漏洩経路が検出されることを確かめる"},
    #   "処理": ["game_result を出力に混ぜるパイプラインを invariance_check に入れ、不合格になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_leaky_pipeline_is_detected(self):
        rng = np.random.default_rng(1)
        samples = [{**make_sample(rng).deploy, **{"game_result": 1.0}} for _ in range(3)]
        samples = [{**s, "game_result": float(rng.choice([-1.0, 1.0]))} for s in samples]

        def leaky(raw):
            v = float(raw["game_result"])
            p = np.full(5, 0.2)
            return StudentOutput(p, v * 0.5, 0.1, 1.0)

        result = invariance_check("future_result_leakage", leaky, samples, ["game_result"], np.random.default_rng(2))
        self.assertFalse(result.passed)

    # {
    #   "責務": {"test_static_scan_flags_post_game_input": "生徒入力に局後項目を入れると静的検査が失敗することを確かめる"},
    #   "処理": ["game_result と teacher_search_tree を入力にした場合を検査する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_static_scan_flags_post_game_input(self):
        results = check_static_visibility(yuna_schema(), ["board_planes", "game_result", "teacher_search_tree"])
        by = {r.check: r for r in results}
        self.assertFalse(by["visibility_scan"].passed)
        self.assertFalse(by["post_game_contamination"].passed)

    # {
    #   "責務": {"test_metadata_shortcut_detected": "出所 metadata を使う生徒が検出されることを確かめる"},
    #   "処理": ["metadata の provenance を出力に混ぜたパイプラインを検査する"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_metadata_shortcut_detected(self):
        rng = np.random.default_rng(3)
        s = make_sample(rng)
        metas = [dict(s.metadata, provenance=f"yuna_league:L{i}") for i in range(3)]
        obs = [{**s.deploy, **s.privileged} for _ in range(3)]

        def shortcut(raw):
            bonus = 0.3 if raw["metadata"]["provenance"].endswith("1") else 0.0
            return StudentOutput(np.full(5, 0.2), bonus, 0.1, 1.0)

        result = metadata_swap_check(shortcut, obs, metas)
        self.assertFalse(result.passed)
        clean = make_pipeline(yuna_schema(), clean_student)
        self.assertTrue(metadata_swap_check(clean, obs, metas).passed)

    # {
    #   "責務": {"test_make_pipeline_uses_only_deploy": "パイプラインが特権値に依存しないことを確かめる"},
    #   "処理": ["特権値だけ違う 2 つの観測値で同じ出力になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def test_make_pipeline_uses_only_deploy(self):
        rng = np.random.default_rng(5)
        s = make_sample(rng)
        raw_a = {**s.deploy, **s.privileged}
        raw_b = {**s.deploy, **{k: v * 0 + 7 for k, v in s.privileged.items()}}
        pipe = make_pipeline(yuna_schema(), clean_student)
        np.testing.assert_allclose(pipe(raw_a).policy, pipe(raw_b).policy)


if __name__ == "__main__":
    unittest.main()
