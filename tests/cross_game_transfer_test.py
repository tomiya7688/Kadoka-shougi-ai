"""ゲーム横断の抽象概念転移 v1 の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "cross_game_transfer"))

import concept_transfer as ct  # noqa: E402


# {
#   "責務": {"CrossGameTransferTest": "抽象概念転移の記録・判定・台帳を確かめる"},
#   "処理": ["判定の境界を確かめる", "手計算の記録と比べる", "不正入力と action head の拒否を確かめる", "negative の集計と台帳の往復を確かめる"],
#   "補足": ["期待値は手計算で書く"]
# }
class CrossGameTransferTest(unittest.TestCase):
    # {
    #   "責務": {"test_judge_boundaries": "差分の境界で positive / neutral / negative が正しく分かれることを確かめる"},
    #   "処理": ["+0.02 は positive", "-0.02 は negative", "0 と幅の内側は neutral"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_judge_boundaries(self) -> None:
        self.assertEqual(ct.judge(0.02), "positive")
        self.assertEqual(ct.judge(-0.02), "negative")
        self.assertEqual(ct.judge(0.0), "neutral")
        self.assertEqual(ct.judge(0.019), "neutral")
        self.assertEqual(ct.judge(-0.019), "neutral")
        self.assertEqual(ct.judge(0.05, margin=0.1), "neutral")

    # {
    #   "責務": {"test_judge_rejects_invalid": "判定の入力が有限の数でないとき拒否されることを確かめる"},
    #   "処理": ["NaN と無限大を拒否する", "負の幅を拒否する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_judge_rejects_invalid(self) -> None:
        with self.assertRaises(ValueError):
            ct.judge(float("nan"))
        with self.assertRaises(ValueError):
            ct.judge(float("inf"))
        with self.assertRaises(ValueError):
            ct.judge(0.1, margin=-0.01)

    # {
    #   "責務": {"test_make_record_hand_computed": "手計算の転移記録（negative）が期待どおりに作られることを確かめる"},
    #   "処理": ["shougi から chess、risk、baseline 0.50、転移 0.44 の差は -0.06 で negative", "action head 共有は False"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_make_record_hand_computed(self) -> None:
        rec = ct.make_record("shougi", "chess", "auxiliary_heads", "risk", 0.50, 0.44)
        self.assertAlmostEqual(rec.delta, -0.06)
        self.assertEqual(rec.verdict, "negative")
        self.assertFalse(rec.action_head_shared)
        self.assertEqual(rec.to_dict()["concept"], "risk")

    # {
    #   "責務": {"test_make_record_rejects_invalid": "未知の識別子・同一ゲーム・範囲外の得点・action head 共有を拒否することを確かめる"},
    #   "処理": ["同一ゲームを拒否する", "未知のゲーム・方法・概念を拒否する", "範囲外と bool の得点を拒否する", "action head 共有を拒否する"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_make_record_rejects_invalid(self) -> None:
        ok = ("shougi", "chess", "auxiliary_heads", "risk", 0.5, 0.5)
        cases = [
            ("shougi", "shougi", "auxiliary_heads", "risk", 0.5, 0.5),
            ("go", "chess", "auxiliary_heads", "risk", 0.5, 0.5),
            ("shougi", "chess", "move_policy", "risk", 0.5, 0.5),
            ("shougi", "chess", "auxiliary_heads", "action", 0.5, 0.5),
            ("shougi", "chess", "auxiliary_heads", "risk", 1.2, 0.5),
            ("shougi", "chess", "auxiliary_heads", "risk", 0.5, -0.1),
            ("shougi", "chess", "auxiliary_heads", "risk", True, 0.5),
            ("shougi", "chess", "auxiliary_heads", "risk", float("nan"), 0.5),
        ]
        for case in cases:
            with self.subTest(case=case):
                with self.assertRaises(ValueError):
                    ct.make_record(*case)
        with self.assertRaises(ValueError):
            ct.make_record(*ok, action_head_shared=True)

    # {
    #   "責務": {"test_concepts_are_abstract": "抽象概念と方法の一覧が仕様の候補と一致し、action や move を含まないことを確かめる"},
    #   "処理": ["概念が 8 件であることを確かめる", "方法が 4 件であることを確かめる", "action と move の語を含まないことを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_concepts_are_abstract(self) -> None:
        self.assertEqual(len(ct.CONCEPTS), 8)
        self.assertEqual(len(ct.METHODS), 4)
        for name in ct.CONCEPTS + ct.METHODS:
            self.assertNotIn("action", name)
            self.assertNotIn("move", name)

    # {
    #   "責務": {"test_summarize_keeps_negative": "集計が判定ごとの件数を数え、negative を省略せず残すことを確かめる"},
    #   "処理": ["positive・neutral・negative を 1 件ずつ作る", "件数と概念別の negative 件数を確かめる", "negative の一覧が 1 件であることを確かめる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_summarize_keeps_negative(self) -> None:
        records = [
            ct.make_record("shougi", "othello", "distillation", "tempo_initiative", 0.40, 0.46),
            ct.make_record("shougi", "mahjong", "contrastive_representation", "uncertainty", 0.50, 0.505),
            ct.make_record("chess", "tetris", "shared_latent_game_heads", "tactical_forcing", 0.60, 0.50),
        ]
        summary = ct.summarize(records)
        self.assertEqual(summary["n_records"], 3)
        self.assertEqual(summary["counts"], {"positive": 1, "neutral": 1, "negative": 1})
        self.assertEqual(summary["negative_by_concept"]["tactical_forcing"], 1)
        self.assertEqual(summary["negative_by_concept"]["risk"], 0)
        self.assertEqual(len(summary["negative_transfers"]), 1)
        self.assertEqual(summary["negative_transfers"][0]["target_game"], "tetris")
        with self.assertRaises(ValueError):
            ct.summarize([{"verdict": "negative"}])

    # {
    #   "責務": {"test_ledger_round_trip": "台帳の書き出しと読み込みで記録が戻り、判定の改ざんは拒否されることを確かめる"},
    #   "処理": ["2 件を書き出して読み戻す", "判定を書き換えた行を読むと ValueError になる"],
    #   "戻り値": "なし（unittest の検査）"
    # }
    def test_ledger_round_trip(self) -> None:
        records = [
            ct.make_record("shougi", "chess", "auxiliary_heads", "risk", 0.50, 0.44),
            ct.make_record("othello", "tetris", "distillation", "long_term_stability", 0.30, 0.35),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "ledger.jsonl"
            ct.write_ledger(path, records)
            self.assertEqual(ct.read_ledger(path), records)
            lines = path.read_text(encoding="utf-8").splitlines()
            tampered = json.loads(lines[0])
            tampered["verdict"] = "positive"
            lines[0] = json.dumps(tampered)
            path.write_text("\n".join(lines) + "\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                ct.read_ledger(path)


if __name__ == "__main__":
    unittest.main()
