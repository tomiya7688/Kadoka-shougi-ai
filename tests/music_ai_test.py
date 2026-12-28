"""音楽 AI（Sonifier、評価器、選択）の検査（標準ライブラリの unittest のみ）。"""

from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "music_ai"))

from music_evaluator import MusicState, state_from_record  # noqa: E402
from music_selector import select_move  # noqa: E402
from music_sonification import MoveEvent, sonify  # noqa: E402


# {
#   "責務": "テスト用の移動手を作る",
#   "引数": {"ply": "手数", "to": "移動先", "kw": "MoveEvent の追加項目"},
#   "戻り値": "奇数手は先手、偶数手は後手の MoveEvent"
# }
def move(ply: int, to: str, **kw) -> MoveEvent:
    fields = {"piece": "G", "from_square": "5i" if to != "5i" else "5h", **kw}
    return MoveEvent(ply=ply, side="black" if ply % 2 else "white", to_square=to, **fields)


# {
#   "責務": {"SonificationTest": "MoveEvent schema と写像の決定性を確かめる"},
#   "処理": ["手計算の期待値、先後反転、往復変換、不正入力を確認する"]
# }
class SonificationTest(unittest.TestCase):
    # {
    #   "責務": "手計算した音高・長さ・強弱と一致することを確かめる",
    #   "処理": ["7f は度数 9 なので主音 48 から 2 オクターブ目の 4 番目"],
    #   "戻り値": "なし"
    # }
    def test_known_mapping(self) -> None:
        note = sonify(MoveEvent(1, "black", "P", "7f", "7g"))
        self.assertEqual((note.pitches, note.duration, note.velocity, note.tension), ((69,), 240, 64, 0))

    # {
    #   "責務": "180 度回転した後手の手が同じ度数の 1 オクターブ下になることを確かめる",
    #   "戻り値": "なし"
    # }
    def test_side_mirror(self) -> None:
        black = sonify(MoveEvent(1, "black", "P", "7f", "7g", captured="S", gives_check=True))
        white = sonify(MoveEvent(2, "white", "P", "3d", "3c", captured="S", gives_check=True))
        self.assertEqual(tuple(p - 12 for p in black.pitches), white.pitches)
        self.assertEqual(black.tension, 80)

    # {
    #   "責務": "詰みが主音への終止になることを確かめる",
    #   "戻り値": "なし"
    # }
    def test_checkmate_resolves(self) -> None:
        note = sonify(move(1, "5b", gives_check=True, terminal="checkmate"))
        self.assertEqual((note.pitches, note.duration, note.tension), ((48,), 960, 0))

    # {
    #   "責務": "schema の往復と不正な手の拒否を確かめる",
    #   "戻り値": "なし"
    # }
    def test_schema(self) -> None:
        event = move(1, "5h")
        self.assertEqual(MoveEvent.from_dict(json.loads(json.dumps(event.to_dict()))), event)
        bad_moves = (
            {"to": "0a"},
            {"to": "5h", "promotion": True},
            {"to": "5h", "from_square": None, "captured": "P"},
        )
        for bad in bad_moves:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                move(1, **bad)
        with self.assertRaises(ValueError):
            MoveEvent.from_dict({**event.to_dict(), "extra": 1})
        with self.assertRaises(ValueError):
            MoveEvent.from_dict({**event.to_dict(), "version": 2})


# {
#   "責務": {"EvaluatorTest": "指標、差分更新、reward hacking 検出を確かめる"}
# }
class EvaluatorTest(unittest.TestCase):
    # {
    #   "責務": "空の曲は全指標が中立で、点が固定値になることを確かめる",
    #   "戻り値": "なし"
    # }
    def test_empty(self) -> None:
        score = MusicState().score()
        self.assertEqual((score.total, score.flags), (500, ()))

    # {
    #   "責務": "枝分かれしても元の状態が変わらず、全再計算と一致することを確かめる",
    #   "戻り値": "なし"
    # }
    def test_incremental(self) -> None:
        record = [move(1, "7f"), move(2, "3d"), move(3, "2f"), move(4, "8d")]
        base = state_from_record(record[:3])
        before = base.score()
        base.append(move(4, "4d"))
        self.assertEqual(base.append(record[3]), state_from_record(record))
        self.assertEqual(base.score(), before)

    # {
    #   "責務": "短い周期の繰り返しが検出されて減点されることを確かめる",
    #   "戻り値": "なし"
    # }
    def test_loop_detected(self) -> None:
        cycle = ["5h", "5b", "5i", "5a"]
        score = state_from_record([move(i + 1, cycle[i % 4]) for i in range(16)]).score()
        self.assertIn("short_loop", score.flags)
        self.assertIn("trivial_motif", score.flags)
        self.assertLess(score.total, 500, score.components)

    # {
    #   "責務": "手順の不整合と終局後の追加を拒否することを確かめる",
    #   "戻り値": "なし"
    # }
    def test_invalid_sequence(self) -> None:
        with self.assertRaises(ValueError):
            state_from_record([move(1, "7f"), move(3, "2f")])
        with self.assertRaises(ValueError):
            state_from_record([move(1, "5b", terminal="checkmate"), move(2, "3d")])


# {
#   "責務": {"SelectorTest": "選択規則、同点、停止理由、多手先の集約を確かめる"}
# }
class SelectorTest(unittest.TestCase):
    # {
    #   "責務": "点が最大の手を入力順に依存せず選ぶことを確かめる",
    #   "戻り値": "なし"
    # }
    def test_argmax(self) -> None:
        state = state_from_record([move(1, "7f"), move(2, "3d")])
        candidates = [move(3, to) for to in ("7e", "2b", "5e", "9a")]
        result = select_move(state, candidates)
        scores = {c.key: state.append(c).score().total for c in candidates}
        expected = min(scores, key=lambda key: (-scores[key], key))
        self.assertEqual((result.move.key, result.stop_reason, result.evaluations), (expected, "completed", 4))
        self.assertGreater(len(set(scores.values())), 1)
        self.assertEqual(select_move(state, candidates[::-1]), result)

    # {
    #   "責務": "同点はキーが小さい手を選ぶことを確かめる",
    #   "処理": ["移動元だけが違う手は同じ音になる"],
    #   "戻り値": "なし"
    # }
    def test_tie(self) -> None:
        candidates = [move(1, "7f", from_square="7h"), move(1, "7f", from_square="6g")]
        self.assertEqual(select_move(MusicState(), candidates).move.key, "G6g7f")

    # {
    #   "責務": "空候補・取消・予算切れ・重複の扱いを確かめる",
    #   "戻り値": "なし"
    # }
    def test_stop_reasons(self) -> None:
        candidates = [move(1, "7f"), move(1, "2f")]
        self.assertEqual(select_move(MusicState(), []).stop_reason, "no_legal_moves")
        cancelled = select_move(MusicState(), candidates, should_cancel=lambda: True)
        self.assertEqual((cancelled.move, cancelled.stop_reason), (None, "cancelled"))
        limited = select_move(MusicState(), candidates, budget=1)
        self.assertEqual((limited.move.to_square, limited.stop_reason), ("2f", "budget_exhausted"))
        with self.assertRaises(ValueError):
            select_move(MusicState(), [candidates[0], candidates[0]])

    # {
    #   "責務": "多手先で相手の手番を平均と最大で集約することを確かめる",
    #   "戻り値": "なし"
    # }
    def test_multi_ply(self) -> None:
        root = move(1, "7f")
        replies = [move(2, "3d"), move(2, "9i")]
        scores = [MusicState().append(root).append(r).score().total for r in replies]
        self.assertNotEqual(scores[0], scores[1])
        for aggregate, want in (("expected", sum(scores) // 2), ("best", max(scores))):
            result = select_move(MusicState(), [root], lambda line: replies, depth=2, aggregate=aggregate)
            self.assertEqual(result.trace, ((root.key, want),))
        with self.assertRaises(ValueError):
            select_move(MusicState(), [root], depth=2)


if __name__ == "__main__":
    unittest.main()
