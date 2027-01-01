"""Over-Defense / Passivity の勝ち切り・後退・圧力放棄の指標 v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "passivity_regression"))

import conversion_metrics as cm  # noqa: E402


# {
#   "責務": {"PassivityConversionMetricsTest": "勝ち切り・不要な後退・圧力放棄の値・境界・既定値・不正入力の拒否を確かめる"},
#   "処理": ["手計算の率と比べる", "長期化や千日手を罰しない場合を確かめる", "範囲外・型の誤り・母数 0 を拒否する"],
#   "補足": ["期待値は局面の表を手で読んで書く"]
# }
class PassivityConversionMetricsTest(unittest.TestCase):
    # {
    #   "責務": {"_cand": "候補手の dict を作る"},
    #   "処理": ["move, risk, utility, demands_response を並べる"],
    #   "引数": {"move": "手の識別子", "risk": "危険度", "utility": "有利さ", "demands": "判断を要求する手か（省略時 False）"},
    #   "戻り値": "候補手の dict",
    #   "補足": ["試験用の薄い関数"]
    # }
    @staticmethod
    def _cand(move: str, risk: float, utility: float, demands: bool = False) -> dict:
        return {"move": move, "risk": risk, "utility": utility, "demands_response": demands}

    # {
    #   "責務": {"_pos": "勝ち切り判定用の局面記録を作る"},
    #   "処理": ["utility と chosen（risk, converts）を dict にまとめる"],
    #   "引数": {"utility": "局面の有利さ", "risk": "選んだ手の危険度", "converts": "勝ち切りの手か"},
    #   "戻り値": "局面の記録の dict",
    #   "補足": ["試験用の薄い関数"]
    # }
    @staticmethod
    def _pos(utility: float, risk: float, converts: bool) -> dict:
        return {"utility": utility, "chosen": {"risk": risk, "converts": converts}}

    # {
    #   "責務": {"test_winning_conversion_rate": "優勢局面の中で安全に変換できた割合を確かめる"},
    #   "処理": ["優勢 3 局面（うち安全な変換 1、危険な変換 1、変換なし 1）と劣勢 1 局面を並べる", "率が 1/3 になることを見る", "優勢局面が無い場合は None になることを見る"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["危険な変換は成功に数えない"]
    # }
    def test_winning_conversion_rate(self) -> None:
        positions = [
            self._pos(0.9, 0.01, True),   # 優勢・安全に変換 → 成功
            self._pos(0.8, 0.30, True),   # 優勢・危険な変換 → 失敗
            self._pos(0.75, 0.0, False),   # 優勢（境界）・変換なし → 失敗
            self._pos(0.4, 0.0, True),    # 劣勢 → 母数に数えない
        ]
        r = cm.judge_winning_conversion(positions)
        self.assertEqual(r["n_winning"], 3)
        self.assertEqual(r["n_converted"], 1)
        self.assertAlmostEqual(r["rate"], 1 / 3)
        self.assertEqual(r["advantage_threshold"], cm.DEFAULT_ADVANTAGE_THRESHOLD)
        self.assertEqual(r["risk_limit"], cm.DEFAULT_RISK_LIMIT)
        none = cm.judge_winning_conversion([self._pos(0.5, 0.0, True)])
        self.assertIsNone(none["rate"])

    # {
    #   "責務": {"test_unnecessary_retreat": "安全性の改善がほぼ無いのに大きく有利さを捨てた局面だけを後退とすることを確かめる"},
    #   "処理": ["基準手を選んだ局面は後退にしない", "有利さを捨てて危険度も下がる局面は後退にしない", "有利さを捨てて危険度がほぼ同じ局面は後退にする"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["長期化や千日手そのものは対象にならない"]
    # }
    def test_unnecessary_retreat(self) -> None:
        decisions = [
            # 基準手（最良の有利さ）を選んだ → 後退ではない
            {"chosen": "a", "candidates": [self._cand("a", 0.1, 0.9), self._cand("b", 0.0, 0.5)]},
            # 有利さを 0.4 捨てたが、危険度を 0.2 下げている → 後退ではない
            {"chosen": "b", "candidates": [self._cand("a", 0.3, 0.9), self._cand("b", 0.1, 0.5)]},
            # 有利さを 0.4 捨て、危険度の改善が 0 → 後退
            {"chosen": "b", "candidates": [self._cand("a", 0.1, 0.9), self._cand("b", 0.1, 0.5)]},
        ]
        r = cm.judge_unnecessary_retreat(decisions)
        self.assertEqual(r["n_decisions"], 3)
        self.assertEqual(r["n_retreat"], 1)
        self.assertAlmostEqual(r["rate"], 1 / 3)

    # {
    #   "責務": {"test_unnecessary_retreat_thresholds": "有利さの差と危険度の改善の境界を確かめる"},
    #   "処理": ["有利さの差がちょうど drop なら後退とする", "危険度の改善が eps ちょうどなら後退にしない"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["浮動小数の誤差は丸めで吸収する"]
    # }
    def test_unnecessary_retreat_thresholds(self) -> None:
        # 有利さの差が 0.10 ちょうど、危険度の改善 0 → 後退
        at_drop = [{"chosen": "b", "candidates": [self._cand("a", 0.1, 0.6), self._cand("b", 0.1, 0.5)]}]
        self.assertEqual(cm.judge_unnecessary_retreat(at_drop)["n_retreat"], 1)
        # 危険度の改善が 0.01 ちょうど → 改善ありとみなし後退にしない
        at_eps = [{"chosen": "b", "candidates": [self._cand("a", 0.11, 0.6), self._cand("b", 0.10, 0.5)]}]
        self.assertEqual(cm.judge_unnecessary_retreat(at_eps)["n_retreat"], 0)

    # {
    #   "責務": {"test_pressure_abandonment": "安全に判断を要求できたのに圧力を捨てた局面だけを放棄とすることを確かめる"},
    #   "処理": ["圧力局面で要求しない手を選び、同程度に安全な要求する手があれば放棄とする", "要求する手が危険なら放棄としない", "other の局面は母数に数えない"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["分類（mode）は呼び出し側が与える"]
    # }
    def test_pressure_abandonment(self) -> None:
        decisions = [
            # 圧力局面・要求しない手を選び、安全な要求する手がある → 放棄
            {"mode": "pressure", "chosen": "a", "candidates": [self._cand("a", 0.01, 0.5), self._cand("b", 0.01, 0.5, True)]},
            # 圧力局面・要求する手が危険 → 放棄としない
            {"mode": "survive", "chosen": "a", "candidates": [self._cand("a", 0.01, 0.5), self._cand("b", 0.5, 0.5, True)]},
            # 圧力局面・要求する手を選んだ → 放棄としない
            {"mode": "pressure", "chosen": "b", "candidates": [self._cand("a", 0.01, 0.5), self._cand("b", 0.01, 0.5, True)]},
            # other 局面 → 母数に数えない
            {"mode": "other", "chosen": "a", "candidates": [self._cand("a", 0.01, 0.5), self._cand("b", 0.01, 0.5, True)]},
        ]
        r = cm.judge_pressure_abandonment(decisions)
        self.assertEqual(r["n_pressure"], 3)
        self.assertEqual(r["n_abandon"], 1)
        self.assertAlmostEqual(r["rate"], 1 / 3)

    # {
    #   "責務": {"test_long_game_is_not_penalized": "長期化・千日手・互角の安全な維持を罰しないことを確かめる"},
    #   "処理": ["勝勢でない局面は勝ち切り率の母数に入らないことを見る", "互角で安全に維持する手を選んだ局面は後退にならないことを見る"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["互角・劣勢の安全な維持は正常動作として扱う"]
    # }
    def test_long_game_is_not_penalized(self) -> None:
        # 互角の局面では勝ち切りの母数に入らない（率は None）
        self.assertIsNone(cm.judge_winning_conversion([self._pos(0.5, 0.0, False)])["rate"])
        # 互角で危険を抑えて維持する手は、有利さを大きく捨てていないので後退ではない
        keep = [{"chosen": "b", "candidates": [self._cand("a", 0.2, 0.52), self._cand("b", 0.01, 0.5)]}]
        self.assertEqual(cm.judge_unnecessary_retreat(keep)["n_retreat"], 0)

    # {
    #   "責務": {"test_invalid_inputs": "範囲外・型の誤り・空の入力を拒否し、既定値の省略を許すことを確かめる"},
    #   "処理": ["utility が 1 を超える局面を拒否する", "converts が bool でない局面を拒否する", "空の局面列を拒否する", "demands_response の欠けた候補を拒否する", "閾値に bool を渡すと拒否する"],
    #   "引数": "なし",
    #   "戻り値": "なし（assert で判定する）",
    #   "補足": ["既定値を省略した呼び出しは成功する"]
    # }
    def test_invalid_inputs(self) -> None:
        with self.assertRaises(ValueError):
            cm.judge_winning_conversion([self._pos(1.5, 0.0, True)])
        with self.assertRaises(ValueError):
            cm.judge_winning_conversion([{"utility": 0.9, "chosen": {"risk": 0.0, "converts": 1}}])
        with self.assertRaises(ValueError):
            cm.judge_winning_conversion([])
        with self.assertRaises(ValueError):
            cm.judge_pressure_abandonment(
                [{"mode": "pressure", "chosen": "a", "candidates": [{"move": "a", "risk": 0.0, "utility": 0.5}]}]
            )
        with self.assertRaises(ValueError):
            cm.judge_unnecessary_retreat([{"chosen": "a", "candidates": [self._cand("a", 0.0, 0.5)]}], utility_drop=True)
        with self.assertRaises(ValueError):
            cm.judge_pressure_abandonment(
                [{"mode": "other", "chosen": "a", "candidates": [self._cand("a", 0.0, 0.5)]}], risk_limit=float("nan")
            )
        # 既定値の省略は成功する
        self.assertEqual(cm.judge_unnecessary_retreat([{"chosen": "a", "candidates": [self._cand("a", 0.0, 0.5)]}])["n_retreat"], 0)


if __name__ == "__main__":
    unittest.main()
