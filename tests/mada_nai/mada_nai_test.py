"""まだない世界（tools/mada_nai）の個体定義・Standard 構成・計測・改善 loop を検査する unittest。"""

from __future__ import annotations

import copy
import sys
import unittest
from pathlib import Path

# tools/mada_nai を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "mada_nai"))

import mada_nai_baseline  # noqa: E402
import mada_nai_benchmark  # noqa: E402
import mada_nai_definition  # noqa: E402
import mada_nai_loop  # noqa: E402


# {
#   "責務": {"valid_definition": "検査が通る個体定義の辞書を作る"},
#   "処理": ["想定構成の全部品に版を入れる", "identity の項目を入れる"],
#   "引数": {},
#   "戻り値": {"definition": "合格する個体定義の辞書"},
#   "エラー": {}
# }
def valid_definition() -> dict:
    return {
        "id": "mada-nai",
        "display_name": "まだない世界",
        "kind": "official",
        "preset_ref": "generic-world-model",
        "components": {name: "v1" for name in mada_nai_definition.REQUIRED_COMPONENTS},
        "planner": {"kind": "puct", "c_puct": 1.5},
        "budget": {"simulations": 200},
        "dataset_recipe": {"source": "league", "holdout": "held-out-v1"},
    }


# {
#   "責務": {"profile": "学習プロファイルの合格例を作る"},
#   "処理": ["採用指標 win_rate・最小利得・最小局数を入れる", "学習器を選定済みにする"],
#   "引数": {"min_gain": "採用に必要な最小利得の文字列", "min_games": "最小局数"},
#   "戻り値": {"profile": "学習プロファイルの辞書"},
#   "エラー": {}
# }
def profile(min_gain: str = "0.05", min_games: int = 10) -> dict:
    return {
        "ai_id": "mada-nai",
        "purpose": "同一 compute の勝率を上げる",
        "target_metric": "win_rate",
        "comparison": {"opponents": ["held-out-a"], "conditions": "同一 compute"},
        "adoption": {"metric": "win_rate", "min_gain": float(min_gain), "min_games": min_games},
        "data": {"source": "league", "holdout": "held-out-v1"},
        "learner": {"kind": "replay_regression"},
    }


# {
#   "責務": {"stats": "採用判定に渡す統計の辞書を作る"},
#   "処理": ["局数・先手勝ち数・時間切れ負け数を入れる"],
#   "引数": {"games": "局数", "a_win": "a の勝ち数"},
#   "戻り値": {"stats": "games・a_win・time_forfeit_loss を持つ辞書"},
#   "エラー": {}
# }
def stats(games: int, a_win: int) -> dict:
    return {"games": games, "a_win": a_win, "time_forfeit_loss": 0}


class DefinitionTest(unittest.TestCase):
    # {
    #   "責務": {"test_valid": "合格する個体定義が不備なしになることを検査する"},
    #   "処理": ["valid_definition を検査する", "不備の理由が空であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_valid(self):
        self.assertEqual(mada_nai_definition.validate_definition(valid_definition()), [])

    # {
    #   "責務": {"test_missing_component": "想定構成の部品が欠けると不備になることを検査する"},
    #   "処理": ["planning 部品を削除する", "不備に planning が含まれることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_missing_component(self):
        definition = valid_definition()
        del definition["components"]["planning"]
        reasons = mada_nai_definition.validate_definition(definition)
        self.assertTrue(any("planning" in reason for reason in reasons))

    # {
    #   "責務": {"test_preset_not_independent": "preset_ref が自分自身を指すと不備になることを検査する"},
    #   "処理": ["preset_ref を公式 ID にする", "不備が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_preset_not_independent(self):
        definition = valid_definition()
        definition["preset_ref"] = "mada-nai"
        self.assertTrue(mada_nai_definition.validate_definition(definition))

    # {
    #   "責務": {"test_identity_deterministic": "同じ定義から同じ版が出て、変えると版が変わることを検査する"},
    #   "処理": ["同じ定義の版を2回求めて一致を確かめる", "budget を変えて版が変わることを確かめる", "版の接頭辞を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_identity_deterministic(self):
        definition = valid_definition()
        version = mada_nai_definition.checkpoint_identity(definition)
        self.assertEqual(version, mada_nai_definition.checkpoint_identity(valid_definition()))
        changed = copy.deepcopy(definition)
        changed["budget"]["simulations"] = 400
        self.assertNotEqual(version, mada_nai_definition.checkpoint_identity(changed))
        self.assertTrue(version.startswith("mada-nai-"))

    # {
    #   "責務": {"test_identity_rejects_invalid": "不備な定義では版を作らないことを検査する"},
    #   "処理": ["identity の項目を空にする", "DefinitionError が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_identity_rejects_invalid(self):
        definition = valid_definition()
        definition["dataset_recipe"] = {}
        with self.assertRaises(mada_nai_definition.DefinitionError):
            mada_nai_definition.checkpoint_identity(definition)

    # {
    #   "責務": {"test_league_entry": "League 登録記録が個体の識別子と版を持つことを検査する"},
    #   "処理": ["league_entry を作る", "id・kind・version を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_league_entry(self):
        entry = mada_nai_definition.league_entry(valid_definition())
        self.assertEqual(entry["id"], "mada-nai")
        self.assertEqual(entry["kind"], "official")
        self.assertEqual(entry["version"], mada_nai_definition.checkpoint_identity(valid_definition()))


class BaselineTest(unittest.TestCase):
    # {
    #   "責務": {"test_standard_config": "既定の Standard 構成が合格することを検査する"},
    #   "処理": ["standard_config を求める", "不備が空であることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_standard_config(self):
        config = mada_nai_baseline.standard_config()
        self.assertEqual(mada_nai_baseline.validate_baseline(config), [])

    # {
    #   "責務": {"test_vram_over_gtx1080": "GTX1080 の上限を超える構成が不備になることを検査する"},
    #   "処理": ["vram_limit_mb を上限より大きくする", "不備に vram の理由が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_vram_over_gtx1080(self):
        config = mada_nai_baseline.standard_config()
        config["vram_limit_mb"] = mada_nai_baseline.GTX1080_VRAM_MB + 1
        reasons = mada_nai_baseline.validate_baseline(config)
        self.assertTrue(any("vram_limit_mb" in reason for reason in reasons))

    # {
    #   "責務": {"test_missing_key": "項目が欠けると不備になることを検査する"},
    #   "処理": ["latent_dim を削除する", "不備に latent_dim が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_missing_key(self):
        config = mada_nai_baseline.standard_config()
        del config["latent_dim"]
        reasons = mada_nai_baseline.validate_baseline(config)
        self.assertTrue(any("latent_dim" in reason for reason in reasons))


class BenchmarkTest(unittest.TestCase):
    # {
    #   "責務": {"test_win_rate": "勝ち・引き分け・負けの勝率を検査する"},
    #   "処理": ["win・draw・loss を含む結果の勝率を求める", "0.5 と一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_win_rate(self):
        self.assertAlmostEqual(mada_nai_benchmark.win_rate(["win", "draw", "loss", "win"]), 0.625)

    # {
    #   "責務": {"test_win_rate_rejects": "空と未知の結果を拒否することを検査する"},
    #   "処理": ["空の配列と未知の結果を渡す", "BenchmarkError が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_win_rate_rejects(self):
        with self.assertRaises(mada_nai_benchmark.BenchmarkError):
            mada_nai_benchmark.win_rate([])
        with self.assertRaises(mada_nai_benchmark.BenchmarkError):
            mada_nai_benchmark.win_rate(["unknown"])

    # {
    #   "責務": {"test_latency_stats": "推論遅延の平均と順位パーセンタイルを検査する"},
    #   "処理": ["1 から 20 までの遅延の統計を求める", "平均・p50・p95 を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_latency_stats(self):
        stats_ = mada_nai_benchmark.latency_stats([float(v) for v in range(1, 21)])
        self.assertAlmostEqual(stats_["mean"], 10.5)
        self.assertEqual(stats_["p50"], 10.0)
        self.assertEqual(stats_["p95"], 19.0)

    # {
    #   "責務": {"test_latency_rejects_negative": "負の遅延を拒否することを検査する"},
    #   "処理": ["負の値を含む配列を渡す", "BenchmarkError が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_latency_rejects_negative(self):
        with self.assertRaises(mada_nai_benchmark.BenchmarkError):
            mada_nai_benchmark.latency_stats([1.0, -2.0])

    # {
    #   "責務": {"test_search_efficiency": "1000 ノードあたりの勝率を検査する"},
    #   "処理": ["勝率 0.5、平均ノード 500 の効率を求める", "1.0 と一致することを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_search_efficiency(self):
        self.assertAlmostEqual(mada_nai_benchmark.search_efficiency(["win", "loss"], 500), 1.0)

    # {
    #   "責務": {"test_calibration_perfect": "予測と結果が完全に一致すると ECE が 0 になることを検査する"},
    #   "処理": ["予測 1.0 で結果 1、予測 0.0 で結果 0 の組を渡す", "ECE が 0 になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_calibration_perfect(self):
        self.assertAlmostEqual(mada_nai_benchmark.calibration_ece([(1.0, 1), (0.0, 0)]), 0.0)

    # {
    #   "責務": {"test_calibration_bad": "予測が外れると ECE が正になることを検査する"},
    #   "処理": ["予測 0.9 で結果 0 の組を渡す", "ECE が 0.9 になることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_calibration_bad(self):
        self.assertAlmostEqual(mada_nai_benchmark.calibration_ece([(0.9, 0)]), 0.9)

    # {
    #   "責務": {"test_worst_group": "相手群ごとの最低勝率と群名を検査する"},
    #   "処理": ["2 群の結果を渡す", "最低の群と勝率を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_worst_group(self):
        worst = mada_nai_benchmark.worst_group_win_rate(
            {"held-out-a": ["win", "win"], "held-out-b": ["loss", "win"]}
        )
        self.assertEqual(worst, {"group": "held-out-b", "win_rate": 0.5})


class LoopTest(unittest.TestCase):
    # {
    #   "責務": {"test_adopt": "勝率が最小利得以上に上がると採用になることを検査する"},
    #   "処理": ["前 40 局 20 勝・後 40 局 30 勝を比べる", "採用（終了コード 0）を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_adopt(self):
        result, code = mada_nai_loop.judge_improvement(
            profile(), stats(40, 20), stats(40, 30)
        )
        self.assertEqual(code, 0)
        self.assertEqual(result["decision"], "adopt")

    # {
    #   "責務": {"test_undetermined": "局数が足りないと判定不能になることを検査する"},
    #   "処理": ["最小局数 10 に対し 5 局を渡す", "判定不能（終了コード 2）を確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_undetermined(self):
        result, code = mada_nai_loop.judge_improvement(
            profile(), stats(5, 2), stats(5, 5)
        )
        self.assertEqual(code, 2)
        self.assertEqual(result["decision"], "undetermined")

    # {
    #   "責務": {"test_wrong_ai_id": "別の AI の学習プロファイルを拒否することを検査する"},
    #   "処理": ["ai_id を別の値にする", "LoopError が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_wrong_ai_id(self):
        other = profile()
        other["ai_id"] = "other-ai"
        with self.assertRaises(mada_nai_loop.LoopError):
            mada_nai_loop.judge_improvement(other, stats(40, 20), stats(40, 30))

    # {
    #   "責務": {"test_invalid_profile": "学習器が未選定のプロファイルを拒否することを検査する"},
    #   "処理": ["learner.kind を undecided にする", "LoopError が出ることを確かめる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_invalid_profile(self):
        invalid = profile()
        invalid["learner"]["kind"] = "undecided"
        with self.assertRaises(mada_nai_loop.LoopError):
            mada_nai_loop.judge_improvement(invalid, stats(40, 20), stats(40, 30))


if __name__ == "__main__":
    unittest.main()
