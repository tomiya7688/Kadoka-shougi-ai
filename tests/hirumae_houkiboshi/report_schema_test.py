"""真昼のほうき星（#308）の候補ごとの報告の形式（report_schema）の単体テスト。

賢者メリースライム向けの仕様（doc/ai/HIRUMAE_HOUKIBOSHI_V1.md の 7 章）を、正しい例と誤った例で確かめる。
"""

import copy
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "hirumae_houkiboshi"))

import report_schema as rs  # noqa: E402

# {
#   "責務": {"_sample_report": "正しい報告の見本（2 手）を作る"},
#   "処理": ["候補 2 件を作り、確率を 9 個にそろえる", "選んだ手を候補の 1 件目にする"],
#   "戻り値": {"report": "報告の辞書"}
# }
def _sample_report() -> dict:
    probs = [0.0, 0.0, 0.0, 0.1, 0.2, 0.3, 0.2, 0.1, 0.1]
    entry = {
        "move": "7g7f",
        "proven": "none",
        "expected_value": 0.05,
        "win_probability": 0.5,
        "comeback_probability": 0.4,
        "downside_probability": 0.3,
        "tail_risk": 0.02,
        "variance": 0.2,
        "cvar": -0.6,
        "probs": probs,
    }
    other = dict(entry, move="2g2f", expected_value=-0.1)
    return {
        "format": rs.REPORT_FORMAT,
        "model_version": "distvalue-linear-v1-test",
        "search": "ab2",
        "policy": "ev",
        "chosen": "7g7f",
        "advantage": 0.05,
        "candidates": [entry, other],
    }


class ReportSchemaTest(unittest.TestCase):
    def test_valid_report_is_accepted(self):
        moves = rs.validate_report(_sample_report())
        self.assertEqual(moves, ["7g7f", "2g2f"])

    def test_wrong_format_is_rejected(self):
        report = _sample_report()
        report["format"] = "other"
        with self.assertRaises(rs.ReportError):
            rs.validate_report(report)

    def test_unknown_search_and_policy_are_rejected(self):
        for key, value in (("search", "beam"), ("policy", "auto")):
            report = _sample_report()
            report[key] = value
            with self.subTest(key=key), self.assertRaises(rs.ReportError):
                rs.validate_report(report)

    def test_chosen_must_be_a_candidate(self):
        report = _sample_report()
        report["chosen"] = "1a1b"
        with self.assertRaises(rs.ReportError):
            rs.validate_report(report)

    def test_probs_must_sum_to_one(self):
        report = _sample_report()
        report["candidates"][0]["probs"][0] = 0.5
        with self.assertRaises(rs.ReportError):
            rs.validate_report(report)

    def test_probs_length_is_nine(self):
        report = _sample_report()
        report["candidates"][0]["probs"] = [1.0]
        with self.assertRaises(rs.ReportError):
            rs.validate_report(report)

    def test_range_and_type_checks(self):
        cases = {
            "expected_value": 2.0,
            "win_probability": -0.1,
            "variance": float("nan"),
            "tail_risk": True,
        }
        for key, value in cases.items():
            report = _sample_report()
            report["candidates"][0][key] = value
            with self.subTest(key=key), self.assertRaises(rs.ReportError):
                rs.validate_report(report)

    def test_usi_move_format(self):
        for move in ("7g7f", "2a2b+", "P*5e"):
            report = _sample_report()
            report["candidates"][0]["move"] = move
            report["chosen"] = move
            with self.subTest(move=move):
                self.assertEqual(rs.validate_report(report)[0], move)
        for move in ("1a1z", "7g7f+x", "p*5e"):
            report = _sample_report()
            report["candidates"][0]["move"] = move
            report["chosen"] = move
            with self.subTest(move=move), self.assertRaises(rs.ReportError):
                rs.validate_report(report)

    def test_missing_model_version_is_rejected(self):
        report = copy.deepcopy(_sample_report())
        report["model_version"] = " "
        with self.assertRaises(rs.ReportError):
            rs.validate_report(report)


if __name__ == "__main__":
    unittest.main()
