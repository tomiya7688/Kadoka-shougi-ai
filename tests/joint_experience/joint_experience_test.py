"""joint_experience.py の対局データ共有・方式選択・CLI を検査する unittest。"""

from __future__ import annotations

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

# tools/joint_experience を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "joint_experience"))

import joint_experience  # noqa: E402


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
        code = joint_experience.main(argv)
    return code, out.getvalue(), err.getvalue()


# {
#   "責務": {"make_row": "games.jsonl の1行の形をした辞書を作る"},
#   "処理": ["必要なキーを埋めた辞書を返す"],
#   "引数": {"moves": "開始局面からの手順（定跡の後）", "opening": "定跡手", "result": "対局結果", "a_is_black": "a が先手か"},
#   "戻り値": {"row": "games.jsonl の1行の辞書"},
#   "エラー": {}
# }
def make_row(moves, opening=(), result="a_win", a_is_black=True) -> dict:
    return {
        "game": 1,
        "a_is_black": a_is_black,
        "result": result,
        "reason": "win",
        "plies": len(moves),
        "opening_moves": list(opening),
        "moves": list(moves),
    }


class TrajectoryTest(unittest.TestCase):
    # {
    #   "責務": {"test_result_maps_to_black_reward": "結果と先手の位置から、先手側の報酬が正しく決まることを検査する"},
    #   "処理": ["a が先手で a_win なら 1", "a が後手で a_win なら 0", "draw なら 0.5", "未知の結果は理由つきで除外する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_result_maps_to_black_reward(self):
        cases = [
            (make_row(["7g7f"], result="a_win", a_is_black=True), 1.0),
            (make_row(["7g7f"], result="a_win", a_is_black=False), 0.0),
            (make_row(["7g7f"], result="b_win", a_is_black=True), 0.0),
            (make_row(["7g7f"], result="draw", a_is_black=True), 0.5),
        ]
        for row, expected in cases:
            traj, reason = joint_experience.trajectory_from_row(row, "A", "B", "g")
            self.assertIsNone(reason)
            self.assertEqual(traj["black_reward"], expected)
        traj, reason = joint_experience.trajectory_from_row(make_row(["7g7f"], result="none"), "A", "B", "g")
        self.assertIsNone(traj)
        self.assertEqual(reason, "result_unknown")

    # {
    #   "責務": {"test_invalid_rows_are_skipped_with_reason": "手数の不一致や手順の欠落を、理由つきで除外することを検査する"},
    #   "処理": ["plies と手数が違う行を除外する", "moves のない行を除外する", "除外件数を理由ごとに数える"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_invalid_rows_are_skipped_with_reason(self):
        bad_plies = make_row(["7g7f", "3c3d"])
        bad_plies["plies"] = 5
        no_moves = {"result": "a_win", "a_is_black": True}
        rows = [bad_plies, no_moves, make_row(["7g7f"])]
        trajectories, skipped = joint_experience.load_trajectories(rows, "A", "B", "games.jsonl")
        self.assertEqual(len(trajectories), 1)
        self.assertEqual(skipped, {"plies_mismatch": 1, "moves_missing": 1})

    # {
    #   "責務": {"test_same_learner_ids_are_rejected": "a と b に同じ学習者 ID を指定したとき、エラーにすることを検査する"},
    #   "処理": ["a と b を同じ ID にして load_trajectories を呼ぶ", "JointExperienceError を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_same_learner_ids_are_rejected(self):
        with self.assertRaises(joint_experience.JointExperienceError):
            joint_experience.load_trajectories([make_row(["7g7f"])], "A", "A", "games.jsonl")


class SamplesTest(unittest.TestCase):
    # {
    #   "責務": {"test_each_ply_belongs_to_the_mover_with_outcome_reward": "各手が指した側の学習者に属し、報酬が指した側の結果になることを検査する"},
    #   "処理": ["a が先手の4手局を作る", "手ごとの学習者と報酬を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_each_ply_belongs_to_the_mover_with_outcome_reward(self):
        traj, _ = joint_experience.trajectory_from_row(make_row(["7g7f", "3c3d", "2g2f", "8c8d"], result="a_win", a_is_black=True), "A", "B", "g")
        samples = joint_experience.samples_from_trajectory(traj)
        self.assertEqual([s["learner"] for s in samples], ["A", "B", "A", "B"])
        self.assertEqual([s["opponent"] for s in samples], ["B", "A", "B", "A"])
        # A は先手で勝ったので、A の手は 1、B の手は 0。
        self.assertEqual([s["reward"] for s in samples], [1.0, 0.0, 1.0, 0.0])

    # {
    #   "責務": {"test_opening_plies_are_exploration_samples": "定跡手の区間が探索サンプルになり、以降が League サンプルになることを検査する"},
    #   "処理": ["定跡2手と本譜2手の局を作る", "source の並びを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_opening_plies_are_exploration_samples(self):
        row = make_row(["2g2f", "8c8d"], opening=["7g7f", "3c3d"])
        traj, _ = joint_experience.trajectory_from_row(row, "A", "B", "g")
        samples = joint_experience.samples_from_trajectory(traj)
        self.assertEqual([s["source"] for s in samples], ["exploration", "exploration", "league", "league"])

    # {
    #   "責務": {"test_one_game_is_shared_by_both_learners": "1局が両方の学習者のサンプルになり、共有データとして再利用されることを検査する"},
    #   "処理": ["A と B の1局から共有サンプルを作る", "学習者ごとのサンプル数と局の数を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_one_game_is_shared_by_both_learners(self):
        traj, _ = joint_experience.trajectory_from_row(make_row(["7g7f", "3c3d"]), "A", "B", "g")
        pool = joint_experience.build_shared_pool([traj])
        report = joint_experience.compare_modes(pool, {"A": "main", "B": "exploiter"})
        self.assertEqual(report["A"]["modes"]["conservative"]["games"], 1)
        self.assertEqual(report["B"]["modes"]["conservative"]["games"], 1)
        self.assertEqual(report["A"]["modes"]["conservative"]["league_total"], 1)
        self.assertEqual(report["B"]["modes"]["conservative"]["league_total"], 1)


class ModeTest(unittest.TestCase):
    # {
    #   "責務": {"make_pool": "同じ局面に複数の League 対局があるサンプル集合を作る"},
    #   "処理": ["A 先手が 7g7f を指す局を2つと、3c3d を指す局を1つ作る", "全局を共有サンプルにする"],
    #   "引数": {},
    #   "戻り値": {"pool": "共有サンプルの配列"},
    #   "エラー": {}
    # }
    @staticmethod
    def make_pool():
        rows = [
            make_row(["7g7f"], result="a_win"),
            make_row(["7g7f"], result="a_win"),
            make_row(["3c3d"], result="a_win"),
            # 定跡手の区間を含む局を1つ加える（探索サンプル）。
            make_row(["2g2f"], opening=["5g5f"], result="a_win"),
        ]
        trajectories, _ = joint_experience.load_trajectories(rows, "A", "B", "games.jsonl")
        return joint_experience.build_shared_pool(trajectories)

    # {
    #   "責務": {"test_conservative_drops_actions_below_support": "支持数の下限に届かない League サンプルを、conservative が落とすことを検査する"},
    #   "処理": ["min_support=2 で conservative を適用する", "1回しか指されなかった手が落ちることを確認する", "探索サンプルは入らないことを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_conservative_drops_actions_below_support(self):
        pool = self.make_pool()
        result = joint_experience.apply_mode(pool, "A", "conservative", min_support=2)
        stats = result["stats"]
        # A の League 手は 7g7f（2回）と 3c3d（1回）の計 3 手。定跡の 5g5f は探索サンプル。
        self.assertEqual(stats["league_total"], 3)
        # 2回指された 7g7f の 2 サンプルだけが残る（支持数 2 以上）。
        self.assertEqual(stats["league_kept"], 2)
        self.assertEqual(stats["dropped_by_support"], 1)
        self.assertEqual(stats["exploration_kept"], 0)
        self.assertTrue(all(s["action"] == "7g7f" for s in result["samples"]))

    # {
    #   "責務": {"test_exploration_augmented_caps_exploration_weight": "探索サンプルの重みの合計が上限を超えないことを検査する"},
    #   "処理": ["上限 0.3 で exploration_augmented を適用する", "League の重みの合計と探索の重みの合計を比べる", "上限 E ≤ L * 0.3 / 0.7 を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_exploration_augmented_caps_exploration_weight(self):
        pool = self.make_pool()
        result = joint_experience.apply_mode(pool, "A", "exploration_augmented", exploration_share_cap=0.3)
        stats = result["stats"]
        self.assertEqual(stats["league_kept"], 3)
        self.assertEqual(stats["exploration_kept"], 1)
        limit = stats["league_weight"] * 0.3 / 0.7
        self.assertLessEqual(stats["exploration_weight"], limit + 1e-9)
        # 探索は 1 件しかないので重みは縮められず、そのまま 1.0 になる。
        self.assertAlmostEqual(stats["exploration_weight"], 1.0)
        self.assertLessEqual(stats["exploration_share"], 0.3)

    # {
    #   "責務": {"test_hybrid_combines_support_and_exploration": "hybrid が支持の絞り込みと探索の上限を両方適用することを検査する"},
    #   "処理": ["hybrid を適用する", "League は支持数で絞られ、探索は入ることを確認する", "探索の割合が上限以下であることを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_hybrid_combines_support_and_exploration(self):
        pool = self.make_pool()
        stats = joint_experience.apply_mode(pool, "A", "hybrid", min_support=2, exploration_share_cap=0.3)["stats"]
        self.assertEqual(stats["league_kept"], 2)
        self.assertEqual(stats["exploration_kept"], 1)
        self.assertLessEqual(stats["exploration_share"], 0.3 + 1e-9)

    # {
    #   "責務": {"test_zero_cap_disables_exploration": "上限 0 のとき探索サンプルが入らないことを検査する"},
    #   "処理": ["exploration_share_cap=0 で exploration_augmented を適用する", "探索の件数と重みが 0 になることを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_zero_cap_disables_exploration(self):
        pool = self.make_pool()
        stats = joint_experience.apply_mode(pool, "A", "exploration_augmented", exploration_share_cap=0)["stats"]
        self.assertEqual(stats["exploration_kept"], 0)
        self.assertEqual(stats["exploration_weight"], 0.0)

    # {
    #   "責務": {"test_compare_modes_uses_same_pool_for_all_modes": "同じ共有データで全方式の統計を作り、3方式とも返ることを検査する"},
    #   "処理": ["main と exploiter の2学習者で compare_modes を呼ぶ", "各学習者に3方式が揃うことを確認する", "役割が一致することを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_compare_modes_uses_same_pool_for_all_modes(self):
        pool = self.make_pool()
        report = joint_experience.compare_modes(pool, {"A": "main", "B": "exploiter"})
        self.assertEqual(set(report["A"]["modes"]), set(joint_experience.MODES))
        self.assertEqual(report["A"]["role"], "main")
        self.assertEqual(report["B"]["role"], "exploiter")

    # {
    #   "責務": {"test_invalid_settings_are_rejected": "方式名・支持数・探索上限・役割の不正値を、エラーにすることを検査する"},
    #   "処理": ["未知の方式を渡す", "支持数 0 を渡す", "探索上限 1 を渡す", "未知の役割を渡す"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_invalid_settings_are_rejected(self):
        pool = self.make_pool()
        err = joint_experience.JointExperienceError
        with self.assertRaises(err):
            joint_experience.apply_mode(pool, "A", "unknown")
        with self.assertRaises(err):
            joint_experience.apply_mode(pool, "A", "conservative", min_support=0)
        with self.assertRaises(err):
            joint_experience.apply_mode(pool, "A", "exploration_augmented", exploration_share_cap=1)
        with self.assertRaises(err):
            joint_experience.compare_modes(pool, {"A": "unknown_role"})

    # {
    #   "責務": {"test_write_mode_datasets_writes_weighted_rows_per_learner_and_mode": "方式ごとの学習データが学習者番号と方式の名前で書かれ、重みの合計が統計と一致することを検査する"},
    #   "処理": ["一時ディレクトリへ書き出す", "学習者2人 x 方式3つ = 6ファイルを確認する", "各行の learner・mode・weight を確認する", "重みの合計を apply_mode の統計と比べる"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_write_mode_datasets_writes_weighted_rows_per_learner_and_mode(self):
        pool = self.make_pool()
        learners = {"A": "main", "B": "exploiter"}
        with tempfile.TemporaryDirectory() as tmp:
            files = joint_experience.write_mode_datasets(pool, learners, Path(tmp) / "out")
            self.assertEqual(len(files), 6)
            self.assertTrue(all(Path(f).exists() for f in files))
            self.assertIn("learner1.conservative.jsonl", files[0])
            for index, learner in enumerate(["A", "B"], start=1):
                for mode in joint_experience.MODES:
                    path = Path(tmp) / "out" / f"learner{index}.{mode}.jsonl"
                    rows = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()]
                    expected = joint_experience.apply_mode(pool, learner, mode)
                    self.assertEqual(len(rows), len(expected["samples"]))
                    self.assertTrue(all(r["learner"] == learner and r["mode"] == mode for r in rows))
                    total = sum(r["weight"] for r in rows)
                    self.assertAlmostEqual(total, expected["stats"]["league_weight"] + expected["stats"]["exploration_weight"])

    # {
    #   "責務": {"test_write_mode_datasets_rejects_invalid_settings": "書き出しで役割・設定が不正なとき、ファイルを作らずにエラーにすることを検査する"},
    #   "処理": ["未知の役割を渡す", "支持数 0 を渡す", "JointExperienceError が出ることを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_write_mode_datasets_rejects_invalid_settings(self):
        pool = self.make_pool()
        err = joint_experience.JointExperienceError
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(err):
                joint_experience.write_mode_datasets(pool, {"A": "unknown_role"}, Path(tmp) / "x")
            with self.assertRaises(err):
                joint_experience.write_mode_datasets(pool, {"A": "main"}, Path(tmp) / "y", min_support=0)
            self.assertFalse((Path(tmp) / "x").exists())


class CliTest(unittest.TestCase):
    # {
    #   "責務": {"test_cli_writes_report_json": "CLI が games.jsonl から方式ごとの統計を JSON で書くことを検査する"},
    #   "処理": ["一時ディレクトリに games.jsonl を作る", "役割つきで CLI を実行する", "終了コード 0 と JSON の内容を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_writes_report_json(self):
        rows = [make_row(["7g7f"]), make_row(["7g7f", "3c3d"], opening=["2g2f"], result="b_win")]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "games.jsonl"
            path.write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
            code, out, err = run_cli([
                "--match", str(path), "A", "B",
                "--learner-role", "A=main",
                "--learner-role", "B=exploiter",
            ])
        self.assertEqual(code, 0, err)
        data = json.loads(out)
        self.assertEqual(data["games"], 2)
        self.assertEqual(data["report"]["A"]["role"], "main")
        self.assertEqual(set(data["report"]["B"]["modes"]), set(joint_experience.MODES))

    # {
    #   "責務": {"test_cli_rejects_missing_role": "役割の無い学習者があるとき、終了コード 1 にすることを検査する"},
    #   "処理": ["役割を1つだけ指定する", "終了コード 1 と標準エラーを確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_rejects_missing_role(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "games.jsonl"
            path.write_text(json.dumps(make_row(["7g7f"])) + "\n", encoding="utf-8")
            code, _, err = run_cli(["--match", str(path), "A", "B", "--learner-role", "A=main"])
        self.assertEqual(code, joint_experience.EXIT_INVALID)
        self.assertIn("役割が指定されていない", err)

    # {
    #   "責務": {"test_cli_returns_read_error_for_missing_file": "存在しないファイルで終了コード 2 になることを検査する"},
    #   "処理": ["存在しないパスで CLI を実行する", "終了コード 2 を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_returns_read_error_for_missing_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = Path(tmp) / "none.jsonl"
            code, _, _ = run_cli(["--match", str(missing), "A", "B", "--learner-role", "A=main", "--learner-role", "B=main"])
        self.assertEqual(code, joint_experience.EXIT_READ_ERROR)

    # {
    #   "責務": {"test_cli_out_dir_writes_datasets": "--out-dir を指定すると、学習データのファイルを書き、written にそのパスを出すことを検査する"},
    #   "処理": ["一時ディレクトリに games.jsonl を作る", "--out-dir つきで CLI を実行する", "終了コード 0、written の件数 6、ファイルの存在を確認する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "エラー": {}
    # }
    def test_cli_out_dir_writes_datasets(self):
        rows = [make_row(["7g7f"]), make_row(["7g7f", "3c3d"], opening=["2g2f"], result="b_win")]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "games.jsonl"
            path.write_text("\n".join(json.dumps(r) for r in rows) + "\n", encoding="utf-8")
            out_dir = Path(tmp) / "datasets"
            code, out, err = run_cli([
                "--match", str(path), "A", "B",
                "--learner-role", "A=main",
                "--learner-role", "B=exploiter",
                "--out-dir", str(out_dir),
            ])
            written = json.loads(out)["written"]
            exists = [Path(p).exists() for p in written]
        self.assertEqual(code, 0, err)
        self.assertEqual(len(written), 6)
        self.assertTrue(all(exists))


if __name__ == "__main__":
    unittest.main()
