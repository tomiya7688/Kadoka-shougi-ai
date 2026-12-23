"""番犬ヌーヌーの provenance（出所タグ）の schema と採用判定の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import provenance as pv  # noqa: E402

# 手計算の設定 hash。{"a":2,"b":1} を正規化した JSON の sha256 の値。
EXPECTED_HASH = "d3626ac30a87e6f7a6428233b3c68299976865fa5508e4267c5415c76af7a772"


# {
#   "責務": {"ProvenanceTest": "provenance の必須キー・形式・設定 hash・採用判定を確かめる"},
#   "処理": ["正しい辞書を受け入れる", "キーの過不足・形式の違反を拒否する", "設定 hash の値と順序非依存を確かめる", "採用判定を確かめる"],
#   "補足": ["期待値は手計算で書く", "将棋の名前を使わず、文字列の識別子で検査する（ゲーム非依存の確認）"]
# }
class ProvenanceTest(unittest.TestCase):
    # {
    #   "責務": {"_valid": "正しい出所タグの辞書を 1 つ作る"},
    #   "戻り値": "出所タグの辞書"
    # }
    @staticmethod
    def _valid() -> dict:
        return {
            "territory_id": "t1",
            "anchor_id": "P3",
            "route_id": "a-b-c",
            "generation": 2,
            "opponent": "",
            "source": "self",
            "deviation_ply": -1,
            "territory_state_at_start": "ROUTE",
            "familiarity": "HIGH",
            "seed": 7,
            "config_hash": EXPECTED_HASH,
        }

    # {
    #   "責務": {"test_valid_is_accepted": "正しい辞書が Provenance になり、列挙と値が入ることを確かめる"},
    #   "処理": ["正しい辞書を parse する", "供給元・状態・段階が列挙になることを見る", "逸脱なしの -1 を受け入れることを見る"]
    # }
    def test_valid_is_accepted(self) -> None:
        parsed = pv.parse_provenance(self._valid())
        self.assertIs(parsed.source, pv.DataSource.SELF)
        self.assertIs(parsed.territory_state_at_start, bt.TerritoryState.ROUTE)
        self.assertIs(parsed.familiarity, bt.FamiliarityLevel.HIGH)
        self.assertEqual(parsed.deviation_ply, -1)
        self.assertEqual(parsed.opponent, "")

    # {
    #   "責務": {"test_missing_and_unknown_keys_are_rejected": "必須キーの不足と未知のキーを拒否することを確かめる"},
    #   "処理": ["キーを 1 つ削って拒否されることを見る", "未知のキーを足して拒否されることを見る"],
    #   "エラー": {"ValueError": "キーの過不足の時"}
    # }
    def test_missing_and_unknown_keys_are_rejected(self) -> None:
        data = self._valid()
        del data["seed"]
        with self.assertRaises(ValueError):
            pv.parse_provenance(data)
        data = self._valid()
        data["extra"] = 1
        with self.assertRaises(ValueError):
            pv.parse_provenance(data)

    # {
    #   "責務": {"test_invalid_values_are_rejected": "空の識別子・未知の列挙・範囲外の整数・不正な hash を拒否することを確かめる"},
    #   "処理": ["空の territory_id を拒否する", "未知の source を拒否する", "未知の状態を拒否する", "deviation_ply が -2 を拒否する", "hash の形式違反を拒否する"],
    #   "エラー": {"ValueError": "形式違反の時"}
    # }
    def test_invalid_values_are_rejected(self) -> None:
        cases = [
            ("territory_id", ""),
            ("source", "other"),
            ("territory_state_at_start", "IN"),
            ("deviation_ply", -2),
            ("config_hash", "ABC"),
            ("familiarity", "MID"),
            ("generation", -1),
        ]
        for key, value in cases:
            with self.subTest(key=key, value=value):
                data = self._valid()
                data[key] = value
                with self.assertRaises(ValueError):
                    pv.parse_provenance(data)

    # {
    #   "責務": {"test_bool_is_not_an_integer": "整数の欄に bool を渡すと TypeError になることを確かめる"},
    #   "処理": ["seed に True を入れる", "TypeError になることを見る"],
    #   "エラー": {"TypeError": "bool を整数欄に入れた時"}
    # }
    def test_bool_is_not_an_integer(self) -> None:
        data = self._valid()
        data["seed"] = True
        with self.assertRaises(TypeError):
            pv.parse_provenance(data)

    # {
    #   "責務": {"test_deviation_ply_accepts_zero_or_more": "逸脱の手数が 0 以上の値を受け入れることを確かめる"},
    #   "処理": ["deviation_ply に 0 を入れて受け入れる", "外れた手数の列挙を確かめる"]
    # }
    def test_deviation_ply_accepts_zero_or_more(self) -> None:
        data = self._valid()
        data["deviation_ply"] = 0
        self.assertEqual(pv.parse_provenance(data).deviation_ply, 0)

    # {
    #   "責務": {"test_config_hash_is_order_independent": "設定 hash が手計算の値と一致し、キーの順序に依存しないことを確かめる"},
    #   "処理": ["{\"a\":2,\"b\":1} の hash が手計算と一致することを見る", "キーの順序を変えても同じ hash になることを見る"]
    # }
    def test_config_hash_is_order_independent(self) -> None:
        self.assertEqual(pv.config_hash({"a": 2, "b": 1}), EXPECTED_HASH)
        self.assertEqual(pv.config_hash({"b": 1, "a": 2}), EXPECTED_HASH)

    # {
    #   "責務": {"test_admission_for_specialist": "自己対局とリーグは採用し、外部は承認があった時だけ採用することを確かめる"},
    #   "処理": ["self と league を採用する", "external を承認なしで不採用にする", "external を承認ありで採用する"]
    # }
    def test_admission_for_specialist(self) -> None:
        self.assertTrue(pv.is_admissible_for_specialist(pv.DataSource.SELF, False))
        self.assertTrue(pv.is_admissible_for_specialist(pv.DataSource.LEAGUE, False))
        self.assertFalse(pv.is_admissible_for_specialist(pv.DataSource.EXTERNAL, False))
        self.assertTrue(pv.is_admissible_for_specialist(pv.DataSource.EXTERNAL, True))


if __name__ == "__main__":
    unittest.main()
