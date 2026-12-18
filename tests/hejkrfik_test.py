"""あなたはhejkrfikfですか？（#322）の逐次 Accept / Reject 選択器の検査（標準ライブラリの unittest のみ）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "hejkrfik"))

import hejkrfik as hk  # noqa: E402


# {
#   "責務": {"_ScriptedModel": "候補の label ごとに決まった P(YES) を返す判定器"},
#   "処理": ["指定の値を返す", "呼ばれた候補の label を記録する"],
#   "フィールド": {"values": "label から P(YES) への対応", "asked": "質問された label の list"},
#   "補足": ["テスト用の判定器。学習済みではない"]
# }
class _ScriptedModel:
    def __init__(self, values: dict, default: float = 0.0) -> None:
        self.values = values
        self.default = default
        self.asked: list[str] = []

    # {
    #   "責務": {"accept_value": "候補の P(YES) を返し、質問を記録する"},
    #   "引数": {"ctx": "質問文脈"},
    #   "戻り値": "float",
    #   "副作用": ["asked に候補の label を追加する"]
    # }
    def accept_value(self, ctx: hk.QuestionContext) -> float:
        label = ctx.move.label()
        self.asked.append(label)
        return self.values.get(label, self.default)


# {
#   "責務": {"_fake_clock": "呼ばれるたびに指定の秒数だけ進むテスト用の時計を作る"},
#   "処理": ["内部の時刻を持つ関数を返す"],
#   "引数": {"step": "1 回の呼び出しで進む秒数"},
#   "戻り値": "時計の関数",
#   "副作用": ["なし"]
# }
def _fake_clock(step: float):
    state = {"t": 0.0}

    # {
    #   "責務": {"now": "時刻を進めてから返す"},
    #   "引数": {},
    #   "戻り値": "秒（float）",
    #   "副作用": ["内部の時刻を進める"]
    # }
    def now() -> float:
        state["t"] += step
        return state["t"]

    return now


def _moves() -> list[hk.Move]:
    # 盤上の移動と駒打ちを混ぜ、正準順序の検査に使う
    return [
        hk.Move(to_sq=22, from_sq=10),
        hk.Move(to_sq=11, from_sq=10),
        hk.Move(to_sq=11, from_sq=10, promote=True),
        hk.Move(to_sq=5, drop_piece="P"),
        hk.Move(to_sq=3, from_sq=40),
    ]


# {
#   "責務": {"SequentialAcceptRejectTest": "逐次 Accept / Reject 選択器の完了条件を確かめる"},
#   "処理": ["正準順序、最初の YES での停止、全NO の周回、上限と fallback、順序、telemetry、manifest を検査する"],
#   "補足": ["期待値は手で数えた値を使う"]
# }
class SequentialAcceptRejectTest(unittest.TestCase):
    # {
    #   "責務": {"test_canonical_order_is_deterministic": "正準順序が入力順に依存しないことを確かめる"},
    #   "処理": ["同じ合法手を逆順にして並べ、同じ結果になるかを比べる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_canonical_order_is_deterministic(self) -> None:
        moves = _moves()
        a = hk.canonical_order(moves)
        b = hk.canonical_order(list(reversed(moves)))
        self.assertEqual(a, b)
        # 盤上の移動は駒打ちより前、移動元の若い順、同じ移動元では不成りが先
        self.assertEqual(a[0], hk.Move(to_sq=11, from_sq=10))
        self.assertEqual(a[1], hk.Move(to_sq=11, from_sq=10, promote=True))
        self.assertEqual(a[-1], hk.Move(to_sq=5, drop_piece="P"))

    # {
    #   "責務": {"test_first_yes_stops_immediately": "最初の YES で後続候補を評価しないことを確かめる"},
    #   "処理": ["2 番目の候補だけ YES にし、質問が 2 件で止まることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_first_yes_stops_immediately(self) -> None:
        moves = hk.canonical_order(_moves())
        model = _ScriptedModel({moves[1].label(): 0.9}, default=0.0)
        config = hk.SelectorConfig(deadline_ms=None)
        decision = hk.select_move(moves, model, config)
        self.assertEqual(decision.move, moves[1])
        self.assertEqual(decision.stop_reason, hk.STOP_FIRST_YES)
        self.assertFalse(decision.is_fallback)
        self.assertEqual(len(model.asked), 2)
        self.assertEqual([r.answer for r in decision.questions], ["NO", "YES"])

    # {
    #   "責務": {"test_no_argmax_when_first_is_yes": "後ろに高い値があっても最初の YES を指すことを確かめる"},
    #   "処理": ["先頭だけ閾値超え、後ろをさらに高くして、先頭の手が選ばれることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_no_argmax_when_first_is_yes(self) -> None:
        moves = hk.canonical_order(_moves())
        model = _ScriptedModel({moves[0].label(): 0.6, moves[4].label(): 1.0})
        decision = hk.select_move(moves, model, hk.SelectorConfig(deadline_ms=None))
        self.assertEqual(decision.move, moves[0])
        self.assertEqual(model.asked, [moves[0].label()])

    # {
    #   "責務": {"test_all_no_wraps_to_first_and_counts_laps": "全 NO で先頭へ戻り周回が増えることを確かめる"},
    #   "処理": ["判定器を常に NO にし、上限 2 周で fallback に入ることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_all_no_wraps_to_first_and_counts_laps(self) -> None:
        moves = hk.canonical_order(_moves())
        model = _ScriptedModel({}, default=0.0)
        config = hk.SelectorConfig(max_laps=2, deadline_ms=None)
        decision = hk.select_move(moves, model, config)
        self.assertEqual(decision.stop_reason, hk.STOP_FALLBACK_LAPS)
        self.assertTrue(decision.is_fallback)
        self.assertEqual(model.asked[len(moves)], moves[0].label())
        self.assertEqual(len(model.asked), len(moves) * 2)
        self.assertEqual(decision.laps, 3)
        self.assertEqual(decision.move, moves[0])

    # {
    #   "責務": {"test_fallback_is_not_counted_as_yes": "fallback の手は YES として数えないことを確かめる"},
    #   "処理": ["上限で止めた Decision の is_fallback と全質問の NO を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_fallback_is_not_counted_as_yes(self) -> None:
        moves = hk.canonical_order(_moves())
        decision = hk.select_move(moves, _ScriptedModel({}), hk.SelectorConfig(max_questions=3, deadline_ms=None))
        self.assertEqual(decision.stop_reason, hk.STOP_FALLBACK_QUESTIONS)
        self.assertTrue(decision.is_fallback)
        self.assertNotIn("YES", [r.answer for r in decision.questions])
        self.assertEqual(len(decision.questions), 3)

    # {
    #   "責務": {"test_deadline_triggers_fallback": "期限を超えると fallback になることを確かめる"},
    #   "処理": ["1 回の時計呼び出しで 1 秒進む時計を使い、期限 1500ms で止まることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_deadline_triggers_fallback(self) -> None:
        moves = hk.canonical_order(_moves())
        config = hk.SelectorConfig(deadline_ms=1500.0)
        decision = hk.select_move(moves, _ScriptedModel({}), config, clock=_fake_clock(1.0))
        self.assertEqual(decision.stop_reason, hk.STOP_FALLBACK_DEADLINE)
        self.assertTrue(decision.is_fallback)

    # {
    #   "責務": {"test_highest_seen_accept_fallback": "質問済みの最大値を fallback に使えることを確かめる"},
    #   "処理": ["3 番目の候補の P(YES) を最大にして、上限到達時の fallback がその手になることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_highest_seen_accept_fallback(self) -> None:
        moves = hk.canonical_order(_moves())
        model = _ScriptedModel({moves[2].label(): 0.4}, default=0.1)
        config = hk.SelectorConfig(max_questions=4, fallback=hk.FALLBACK_HIGHEST_SEEN_ACCEPT, deadline_ms=None)
        decision = hk.select_move(moves, model, config)
        self.assertEqual(decision.move, moves[2])
        self.assertTrue(decision.is_fallback)

    # {
    #   "責務": {"test_shuffled_is_seeded": "同じ seed の順序は再現し、違う seed では順序が変わることを確かめる"},
    #   "処理": ["seed 1 を 2 回と seed 2 を 1 回並べ、比べる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_shuffled_is_seeded(self) -> None:
        moves = _moves()
        a = hk.order_moves(moves, hk.ORDER_SHUFFLED, seed=1)
        b = hk.order_moves(moves, hk.ORDER_SHUFFLED, seed=1)
        c = hk.order_moves(moves, hk.ORDER_SHUFFLED, seed=2)
        self.assertEqual(a, b)
        self.assertEqual(sorted(a, key=lambda m: m.key()), hk.canonical_order(moves))
        self.assertNotEqual(a, c)

    # {
    #   "責務": {"test_adversarial_requires_rank": "adversarial は順位関数が無いと失敗することを確かめる"},
    #   "処理": ["順位関数なしで呼び、ValueError になることを見る", "順位関数ありで昇順になることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_adversarial_requires_rank(self) -> None:
        moves = _moves()
        with self.assertRaises(ValueError):
            hk.order_moves(moves, hk.ORDER_ADVERSARIAL)
        ordered = hk.order_moves(moves, hk.ORDER_ADVERSARIAL, adversary_rank=lambda m: -m.to_sq)
        self.assertEqual(ordered[0].to_sq, max(m.to_sq for m in moves))

    # {
    #   "責務": {"test_invalid_config_is_rejected": "不正な設定を拒否することを確かめる"},
    #   "処理": ["max_laps 0 と未知の fallback で ValueError を確かめる"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_invalid_config_is_rejected(self) -> None:
        with self.assertRaises(ValueError):
            hk.SelectorConfig(max_laps=0).validate()
        with self.assertRaises(ValueError):
            hk.SelectorConfig(fallback="unknown").validate()

    # {
    #   "責務": {"test_no_moves": "合法手が無い時は手を返さないことを確かめる"},
    #   "処理": ["空の候補で select_move を呼ぶ"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_no_moves(self) -> None:
        decision = hk.select_move([], _ScriptedModel({}), hk.SelectorConfig())
        self.assertIsNone(decision.move)
        self.assertEqual(decision.stop_reason, hk.STOP_NO_MOVES)

    # {
    #   "責務": {"test_telemetry_and_order_sensitivity": "telemetry 集計と順序感度の枠を確かめる"},
    #   "処理": ["全 NO 2 周の fallback と即 YES の決定を集計し、率を見る", "順序感度の結果の形を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_telemetry_and_order_sensitivity(self) -> None:
        moves = hk.canonical_order(_moves())
        config = hk.SelectorConfig(max_laps=1, deadline_ms=None)
        fallback = hk.select_move(moves, _ScriptedModel({}), config)
        first = hk.select_move(moves, _ScriptedModel({moves[0].label(): 1.0}), config)
        summary = hk.telemetry_summary([fallback, first])
        self.assertEqual(summary["count"], 2)
        self.assertEqual(summary["fallback_rate"], 0.5)
        self.assertEqual(summary["first_candidate_yes_rate"], 0.5)
        sensitivity = hk.order_sensitivity(
            [moves], _ScriptedModel({moves[2].label(): 1.0}), hk.SelectorConfig(deadline_ms=None),
            methods=(hk.ORDER_CANONICAL, hk.ORDER_REVERSE), seed=0,
        )
        self.assertEqual(set(sensitivity), {hk.ORDER_CANONICAL, hk.ORDER_REVERSE})
        self.assertEqual(sensitivity[hk.ORDER_CANONICAL]["agreement_with_canonical"], 1.0)

    # {
    #   "責務": {"test_order_sensitivity_covers_adversarial": "順序偏り検査の4方式（canonical / reverse / shuffled / adversarial）が結果に揃うことを確かめる"},
    #   "処理": ["adversary_rank を渡し、4方式すべてで順序感度を計測する", "adversarial が結果に入り、各方式の一致率と質問数の欄があることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"],
    #   "補足": ["Issue #322 の Order Bias Test（完了条件 15）の合成データ側の検査。実局面の評価は依存: #217"]
    # }
    def test_order_sensitivity_covers_adversarial(self) -> None:
        moves = hk.canonical_order(_moves())
        methods = (hk.ORDER_CANONICAL, hk.ORDER_REVERSE, hk.ORDER_SHUFFLED, hk.ORDER_ADVERSARIAL)
        # 逆順の位置を順位にし、adversarial が canonical と違う順で問うようにする
        rank = {move.key(): -index for index, move in enumerate(moves)}
        sensitivity = hk.order_sensitivity(
            [moves], _ScriptedModel({moves[1].label(): 1.0}), hk.SelectorConfig(deadline_ms=None),
            methods=methods, seed=0, adversary_rank=lambda move: rank[move.key()],
        )
        self.assertEqual(set(sensitivity), set(methods))
        for method in methods:
            self.assertIn("agreement_with_canonical", sensitivity[method])
            self.assertIn("avg_questions", sensitivity[method])
            self.assertIn("fallback_rate", sensitivity[method])
        self.assertEqual(sensitivity[hk.ORDER_CANONICAL]["agreement_with_canonical"], 1.0)

    # {
    #   "責務": {"test_manifest_required_fields": "manifest の必須項目と identity を確かめる"},
    #   "処理": ["公式版と Pure 版の identity が違うこと、必須項目が揃うこと、項目を欠くと検出されることを見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_manifest_required_fields(self) -> None:
        config = hk.SelectorConfig()
        official = hk.build_manifest(config, official=True)
        pure = hk.build_manifest(config, official=False)
        self.assertEqual(hk.validate_manifest(official), [])
        self.assertEqual(hk.validate_manifest(pure), [])
        self.assertEqual(pure["machine_name"], "pure_sequential_accept_reject_v1")
        self.assertNotEqual(official["participant_id"], pure["participant_id"])
        broken = dict(pure)
        del broken["order_method"]
        self.assertEqual(hk.validate_manifest(broken), ["order_method"])

    # {
    #   "責務": {"test_expert_response_shape": "メリースライム Expert 向けの応答形式を確かめる"},
    #   "処理": ["2 手目で YES になった Decision を応答にし、各 field を見る"],
    #   "戻り値": "なし",
    #   "副作用": ["なし"]
    # }
    def test_expert_response_shape(self) -> None:
        moves = hk.canonical_order(_moves())
        decision = hk.select_move(moves, _ScriptedModel({moves[1].label(): 0.9}), hk.SelectorConfig(deadline_ms=None))
        response = hk.expert_response(decision)
        self.assertEqual(response["selected_move"], moves[1].label())
        self.assertEqual(response["question_count"], 2)
        self.assertEqual(response["rejected_candidates"], [moves[0].label()])
        self.assertFalse(response["is_fallback"])


if __name__ == "__main__":
    unittest.main()
