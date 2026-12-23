"""ハイパーアルコールの部品の検査（標準ライブラリの unittest のみを使う、Issue #348）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "hyper_alcohol"))

import hyper_alcohol_parts as ha  # noqa: E402


# {
#   "責務": {"HyperAlcoholPartsTest": "数式・RefutationMap・identity 制約・Alcohol State の遷移を確かめる"},
#   "処理": ["数式の手計算の値を確かめる", "範囲外や欠落の入力を拒否することを確かめる", "死んだ枝を自己対局から外すことを確かめる", "identity と遷移表の境界を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の局面は使わず、分岐の識別子と出所だけで検査する"]
# }
class HyperAlcoholPartsTest(unittest.TestCase):
    # 攻めの濃度は5成分の和になることを確かめる。
    # {"処理": ["成分 0.1, 0.2, 0.3, 0.4, 0.5 の和は 1.5 になるか見る"]}
    def test_alcohol_concentration_is_sum_of_five_terms(self) -> None:
        value = ha.alcohol_concentration(
            tactical_commitment=0.1,
            irreversible_attack_moves=0.2,
            sacrifice_amount=0.3,
            king_exposure=0.4,
            knight_overextension=0.5,
        )
        self.assertAlmostEqual(value, 1.5)

    # 濃度の成分が [0, 1] の外なら拒否することを確かめる。
    # {"処理": ["成分を 1.2 にすると ValueError になるか見る"]}
    def test_alcohol_concentration_rejects_out_of_range(self) -> None:
        with self.assertRaises(ValueError):
            ha.alcohol_concentration(
                tactical_commitment=1.2,
                irreversible_attack_moves=0.0,
                sacrifice_amount=0.0,
                king_exposure=0.0,
                knight_overextension=0.0,
            )

    # 桂の価値は正の成分から負の成分を引いた値になることを確かめる。
    # {"処理": ["正の和 0.9 + 0.5 + 0.4 + 0.2 = 2.0 から、負の和 0.3 + 0.6 + 0.1 = 1.0 を引くと 1.0 になるか見る"]}
    def test_advanced_knight_value_subtracts_negative_terms(self) -> None:
        value = ha.advanced_knight_value(
            fork_pressure=0.9,
            square_control=0.5,
            tempo_gain=0.4,
            attack_synergy=0.2,
            capture_risk=0.3,
            retreat_impossibility=0.6,
            stranded_probability=0.1,
        )
        self.assertAlmostEqual(value, 1.0)

    # 桂の価値は負の値にもなりうることを確かめる。
    # {"処理": ["捕獲リスク 1.0 だけ大きい場合、正の成分が 0 なら -1.0 になるか見る"]}
    def test_advanced_knight_value_can_be_negative(self) -> None:
        value = ha.advanced_knight_value(
            fork_pressure=0.0,
            square_control=0.0,
            tempo_gain=0.0,
            attack_synergy=0.0,
            capture_risk=1.0,
            retreat_impossibility=0.0,
            stranded_probability=0.0,
        )
        self.assertAlmostEqual(value, -1.0)

    # 鬼殺しの総合価値は4成分の式どおりになることを確かめる。
    # {"処理": ["0.5 + 0.2 + 0.1 - 0.3 = 0.5 になるか見る"]}
    def test_onigoroshi_value_formula(self) -> None:
        value = ha.onigoroshi_value(
            best_response_value=0.5,
            exploit_upside=0.2,
            transition_value=0.1,
            refutation_risk=0.3,
        )
        self.assertAlmostEqual(value, 0.5)

    # BestResponseValue を省略すると拒否される（キーワード引数は必須）ことを確かめる。
    # {"処理": ["best_response_value を渡さない呼び出しが TypeError になるか見る"]}
    def test_onigoroshi_value_requires_best_response(self) -> None:
        with self.assertRaises(TypeError):
            ha.onigoroshi_value(  # type: ignore[call-arg]
                exploit_upside=0.2,
                transition_value=0.1,
                refutation_risk=0.3,
            )

    # 有限でない BestResponseValue は拒否されることを確かめる。
    # {"処理": ["NaN を渡すと ValueError になるか見る"]}
    def test_onigoroshi_value_rejects_nan(self) -> None:
        with self.assertRaises(ValueError):
            ha.onigoroshi_value(
                best_response_value=float("nan"),
                exploit_upside=0.0,
                transition_value=0.0,
                refutation_risk=0.0,
            )

    # 奇襲依存度は勝率の差になることを確かめる。
    # {"処理": ["0.6 - 0.45 = 0.15 になるか見る"]}
    def test_surprise_dependency_is_hidden_minus_open(self) -> None:
        value = ha.surprise_dependency(win_rate_hidden=0.6, win_rate_open=0.45)
        self.assertAlmostEqual(value, 0.15)

    # 回収価値は正の成分から永続的な構造損失を引いた値になることを確かめる。
    # {"処理": ["0.5 + 0.4 + 0.3 + 0.2 - 0.6 = 0.8 になるか見る"]}
    def test_recovery_value_formula(self) -> None:
        value = ha.recovery_value(
            survival=0.5,
            transition_quality=0.4,
            compensation=0.3,
            future_attack=0.2,
            permanent_structure_loss=0.6,
        )
        self.assertAlmostEqual(value, 0.8)

    # 登録した分岐の既定状態は ALIVE で、反駁すると REFUTED になることを確かめる。
    # {"処理": ["分岐を登録して ALIVE を確かめる", "既知の最善応手で反駁して REFUTED を確かめる"]}
    def test_refutation_changes_status(self) -> None:
        refutation_map = ha.RefutationMap()
        refutation_map.add_branch(ha.Branch("b1", ha.Provenance.CLASSICAL_ONIGOROSHI))
        self.assertIs(refutation_map.status("b1"), ha.BranchStatus.ALIVE)
        refutation_map.refute("b1", "defense_a")
        self.assertIs(refutation_map.status("b1"), ha.BranchStatus.REFUTED)

    # 反駁済みの枝は自己対局の対象から外れ、残りは順序を保つことを確かめる。
    # {"処理": ["b1 と b3 を反駁し、b1, b2, b3 から b2 だけが残るか見る"]}
    def test_selfplay_targets_exclude_dead_branches(self) -> None:
        refutation_map = ha.RefutationMap()
        for branch_id in ("b1", "b2", "b3"):
            refutation_map.add_branch(
                ha.Branch(branch_id, ha.Provenance.NEW_ONIGOROSHI)
            )
        refutation_map.refute("b1", "defense_a")
        refutation_map.refute("b3", "defense_b")
        self.assertEqual(refutation_map.selfplay_targets(["b1", "b2", "b3"]), ["b2"])

    # 反駁の被覆率は反駁済みの割合になることを確かめる。
    # {"処理": ["4 分岐中 1 つ反駁で 0.25 になるか見る", "分岐が無いと 0.0 になるか見る"]}
    def test_coverage_is_refuted_ratio(self) -> None:
        refutation_map = ha.RefutationMap()
        self.assertEqual(refutation_map.coverage(), 0.0)
        for branch_id in ("b1", "b2", "b3", "b4"):
            refutation_map.add_branch(ha.Branch(branch_id, ha.Provenance.RECOVERY))
        refutation_map.refute("b2", "defense_a")
        self.assertAlmostEqual(refutation_map.coverage(), 0.25)

    # 重複登録、未登録の分岐、空の応手は拒否されることを確かめる。
    # {"処理": ["同じ識別子の登録、未登録の反駁、空の応手が例外になるか見る"]}
    def test_refutation_map_rejects_invalid_operations(self) -> None:
        refutation_map = ha.RefutationMap()
        refutation_map.add_branch(ha.Branch("b1", ha.Provenance.DESCENDANT))
        with self.assertRaises(ValueError):
            refutation_map.add_branch(ha.Branch("b1", ha.Provenance.DESCENDANT))
        with self.assertRaises(ValueError):
            refutation_map.refute("missing", "defense_a")
        with self.assertRaises(ValueError):
            refutation_map.refute("b1", "  ")
        with self.assertRaises(ValueError):
            refutation_map.selfplay_targets(["missing"])

    # 空の識別子の分岐は作れないことを確かめる。
    # {"処理": ["空白だけの branch_id で ValueError になるか見る"]}
    def test_branch_rejects_blank_id(self) -> None:
        with self.assertRaises(ValueError):
            ha.Branch(" ", ha.Provenance.CLASSICAL_ONIGOROSHI)

    # 鬼殺し Family の内側の出所は通り、相手側の知識の出所は拒否されることを確かめる。
    # {"処理": ["CLASSICAL_ONIGOROSHI は通るか見る", "KNOWN_CLASSICAL_DEFENSE は ValueError になるか見る"]}
    def test_identity_check_splits_family_from_opponent_knowledge(self) -> None:
        ha.check_identity(ha.Provenance.CLASSICAL_ONIGOROSHI)
        ha.check_identity(ha.Provenance.DESCENDANT)
        with self.assertRaises(ValueError):
            ha.check_identity(ha.Provenance.KNOWN_CLASSICAL_DEFENSE)
        with self.assertRaises(ValueError):
            ha.check_identity(ha.Provenance.MODERN_ENGINE_REFUTATION)

    # 遷移表に沿った進行は通り、表にない遷移は拒否され、OUTSIDE から進めないことを確かめる。
    # {"処理": ["SOBER_SETUP -> FIRST_SHOT -> HIGH -> HYPER を通す", "SOBER_SETUP -> HYPER を拒否する", "OUTSIDE から進めない"]}
    def test_alcohol_tracker_follows_transition_table(self) -> None:
        tracker = ha.AlcoholTracker()
        tracker.advance(ha.AlcoholState.FIRST_SHOT)
        tracker.advance(ha.AlcoholState.HIGH)
        tracker.advance(ha.AlcoholState.HYPER)
        self.assertIs(tracker.state, ha.AlcoholState.HYPER)
        self.assertEqual(
            tracker.history,
            (
                ha.AlcoholState.SOBER_SETUP,
                ha.AlcoholState.FIRST_SHOT,
                ha.AlcoholState.HIGH,
                ha.AlcoholState.HYPER,
            ),
        )
        with self.assertRaises(ValueError):
            ha.AlcoholTracker().advance(ha.AlcoholState.HYPER)
        outside = ha.AlcoholTracker()
        outside.advance(ha.AlcoholState.OUTSIDE)
        with self.assertRaises(ValueError):
            outside.advance(ha.AlcoholState.SOBER_SETUP)

    # 遷移表の全ての遷移先は定義済みの段階であり、自分自身への遷移を含まないことを確かめる。
    # {"処理": ["各状態の遷移先が表のキーに含まれるか見る", "自己遷移が無いか見る"]}
    def test_transition_table_is_closed_and_has_no_self_loop(self) -> None:
        for source, targets in ha.ALLOWED_TRANSITIONS.items():
            self.assertNotIn(source, targets)
            for target in targets:
                self.assertIn(target, ha.ALLOWED_TRANSITIONS)


if __name__ == "__main__":
    unittest.main()
