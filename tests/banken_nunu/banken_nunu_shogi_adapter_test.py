"""番犬ヌーヌーの将棋 adapter（anchor / route の取り込みと OpeningProvider）の検査（標準ライブラリの unittest のみを使う）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import banken_nunu_territory as bt  # noqa: E402
import shogi_adapter as sa  # noqa: E402

START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
AFTER_7G7F = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2"
AFTER_3C3D = "lnsgkgsnl/1r5b1/pppppp1pp/6p2/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL b - 3"
AFTER_2G2F = "lnsgkgsnl/1r5b1/pppppp1pp/6p2/9/2P4P1/PPPPPPP1P/1B5R1/LNSGKGSNL w - 4"

# 検査用の着手適用。表に無い着手は不正として ValueError にする（将棋の合法手生成は使わない）。
# {
#   "責務": {"_FAKE_TABLE": "検査用の (局面, 着手) から次の局面への対応表"},
#   "補足": ["実際の盤面の遷移ではなく、走査の動作を確かめるための固定表"]
# }
FAKE_TABLE = {
    (START_SFEN, "7g7f"): AFTER_7G7F,
    (AFTER_7G7F, "3c3d"): AFTER_3C3D,
    (AFTER_3C3D, "2g2f"): AFTER_2G2F,
}


# {
#   "責務": {"_fake_apply_move": "検査用の表で着手を適用し、表に無い着手は ValueError にする"},
#   "引数": {"sfen": "現在の局面", "move": "USI の着手"},
#   "戻り値": {"sfen": "着手後の局面"},
#   "エラー": {"ValueError": "表に無い着手の時"}
# }
def _fake_apply_move(sfen: str, move: str) -> str:
    if (sfen, move) not in FAKE_TABLE:
        raise ValueError(f"不正な着手: {move}")
    return FAKE_TABLE[(sfen, move)]


# {
#   "責務": {"ShogiAdapterTest": "将棋 adapter の局面識別子・経路・縄張り仕様・anchor 到達・OpeningProvider を確かめる"},
#   "処理": ["局面識別子を確かめる", "経路と仕様の検査を確かめる", "設定ファイルの取り込みを確かめる", "anchor 到達の走査を確かめる", "OpeningProvider の選択を確かめる"],
#   "補足": ["期待値は手計算で書く"]
# }
class ShogiAdapterTest(unittest.TestCase):
    # {
    #   "責務": {"_spec": "将棋の縄張り仕様の辞書を作る"},
    #   "戻り値": {"spec": "USI と SFEN で書いた縄張り仕様"}
    # }
    @staticmethod
    def _spec() -> dict[str, object]:
        return {
            "territory_id": "t_shogi",
            "ruleset": "std",
            "canonical_routes": [["7g7f", "3c3d", "2g2f"]],
            "anchor_sfens": [AFTER_2G2F],
            "allowed_variations": [["7g7f", "8c8d"]],
            "max_opening_ply": 6,
        }

    # {
    #   "責務": {"test_sfen_position_id_drops_move_counter": "SFEN の手数を除いた識別子になることを確かめる"},
    #   "処理": ["手数付きと無しの識別子を比べる", "項目不足を拒否する"]
    # }
    def test_sfen_position_id_drops_move_counter(self) -> None:
        self.assertEqual(sa.sfen_position_id(START_SFEN + " 1"), sa.sfen_position_id(START_SFEN))
        with self.assertRaises(ValueError):
            sa.sfen_position_id("lnsgkgsnl/9")

    # {
    #   "責務": {"test_route_and_spec_validation": "USI の形式を検査し、縄張り仕様を変換することを確かめる"},
    #   "処理": ["不正な着手を拒否する", "仕様から縄張りを作り game_id が shogi になることを見る", "必須キーの不足を拒否する"]
    # }
    def test_route_and_spec_validation(self) -> None:
        with self.assertRaises(ValueError):
            sa.route_from_usi(["7g7f", "xx"])
        territory = sa.territory_from_spec(self._spec())
        self.assertEqual(territory.game_id, "shogi")
        self.assertEqual(territory.canonical_routes[0], ("7g7f", "3c3d", "2g2f"))
        self.assertEqual(territory.anchor_positions, (sa.sfen_position_id(AFTER_2G2F),))
        spec = self._spec()
        del spec["ruleset"]
        with self.assertRaises(ValueError):
            sa.territory_from_spec(spec)

    # {
    #   "責務": {"test_load_territory_spec_from_file": "設定ファイルの JSON から縄張り仕様を取り込めることを確かめる"},
    #   "処理": ["正しい JSON を一時ファイルに書いて読む", "縄張りに変換できることを見る", "辞書でない JSON と不正な JSON を拒否する", "必須キーの不足を拒否する"]
    # }
    def test_load_territory_spec_from_file(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "good.json"
            good.write_text(json.dumps(self._spec()), encoding="utf-8")
            spec = sa.load_territory_spec(good)
            self.assertEqual(sa.territory_from_spec(spec).territory_id, "t_shogi")

            not_dict = Path(tmp) / "list.json"
            not_dict.write_text("[1, 2]", encoding="utf-8")
            with self.assertRaises(ValueError):
                sa.load_territory_spec(not_dict)

            broken = Path(tmp) / "broken.json"
            broken.write_text("{", encoding="utf-8")
            with self.assertRaises(ValueError):
                sa.load_territory_spec(broken)

            missing_key = Path(tmp) / "missing.json"
            partial = self._spec()
            del partial["anchor_sfens"]
            missing_key.write_text(json.dumps(partial), encoding="utf-8")
            with self.assertRaises(ValueError):
                sa.load_territory_spec(missing_key)

    # {
    #   "責務": {"test_territory_from_file_entry": "設定ファイルから縄張りを取り込み、anchor 到達の走査まで通ることを確かめる（#509）"},
    #   "処理": ["正しい設定ファイルから縄張りを作る", "作った縄張りを走査して anchor 到達を確かめる", "anchor を外した設定を走査で拒否する", "存在しないファイルは OSError で失敗させる"]
    # }
    def test_territory_from_file_entry(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "territory.json"
            good.write_text(json.dumps(self._spec()), encoding="utf-8")
            territory = sa.territory_from_file(good)
            self.assertEqual(territory.territory_id, "t_shogi")
            self.assertEqual(sa.verify_territory_anchors(territory, START_SFEN, _fake_apply_move), (3,))

            unreachable = self._spec()
            unreachable["anchor_sfens"] = [START_SFEN.replace(" b - 1", " w - 9")]
            bad = Path(tmp) / "unreachable.json"
            bad.write_text(json.dumps(unreachable), encoding="utf-8")
            with self.assertRaises(ValueError):
                sa.verify_territory_anchors(sa.territory_from_file(bad), START_SFEN, _fake_apply_move)

        with self.assertRaises(OSError):
            sa.territory_from_file(Path("/nonexistent/territory.json"))

    # {
    #   "責務": {"test_load_verified_territory": "取り込みの入口が走査まで行い、到達しない設定を入口で拒否することを確かめる（#509）"},
    #   "処理": ["到達する設定で縄張りと手数の列を得る", "到達しない設定を入口で ValueError にする"]
    # }
    def test_load_verified_territory(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            good = Path(tmp) / "territory.json"
            good.write_text(json.dumps(self._spec()), encoding="utf-8")
            territory, plies = sa.load_verified_territory(good, START_SFEN, _fake_apply_move)
            self.assertEqual(territory.territory_id, "t_shogi")
            self.assertEqual(plies, (3,))

            unreachable = self._spec()
            unreachable["anchor_sfens"] = [START_SFEN.replace(" b - 1", " w - 9")]
            bad = Path(tmp) / "unreachable.json"
            bad.write_text(json.dumps(unreachable), encoding="utf-8")
            with self.assertRaises(ValueError):
                sa.load_verified_territory(bad, START_SFEN, _fake_apply_move)

    # {
    #   "責務": {"test_verify_route_reaches_anchor":"正規経路が anchor に到達する手数を返し、到達しない経路を拒否することを確かめる"},
    #   "処理": ["3 手目で anchor に到達する経路の手数を見る", "anchor を含まない経路を拒否する", "apply_move が拒否した着手を伝える"]
    # }
    def test_verify_route_reaches_anchor(self) -> None:
        anchors = {sa.sfen_position_id(AFTER_2G2F)}
        route = ("7g7f", "3c3d", "2g2f")
        self.assertEqual(sa.verify_route_reaches_anchor(START_SFEN, route, anchors, _fake_apply_move), 3)
        with self.assertRaises(ValueError):
            sa.verify_route_reaches_anchor(START_SFEN, ("7g7f", "3c3d"), anchors, _fake_apply_move)
        with self.assertRaises(ValueError):
            sa.verify_route_reaches_anchor(START_SFEN, ("8c8d",), anchors, _fake_apply_move)

    # {
    #   "責務": {"test_verify_territory_anchors": "縄張りの全ての正規経路が anchor に到達することを確かめる"},
    #   "処理": ["到達する縄張りで手数の列を見る", "到達しない正規経路がある縄張りを拒否する"]
    # }
    def test_verify_territory_anchors(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        self.assertEqual(sa.verify_territory_anchors(territory, START_SFEN, _fake_apply_move), (3,))
        # 走査で到達しない局面（手番だけ異なる開始局面）を anchor にすると拒否される
        spec = self._spec()
        spec["anchor_sfens"] = [START_SFEN.replace(" b - 1", " w - 9")]
        bad = sa.territory_from_spec(spec)
        with self.assertRaises(ValueError):
            sa.verify_territory_anchors(bad, START_SFEN, _fake_apply_move)

    # {
    #   "責務": {"test_observation_from_shogi_classifies": "将棋の履歴から作った観測が縄張りの ROUTE になることを確かめる"},
    #   "処理": ["正規経路の 1 手目を渡す", "ROUTE になることを見る"]
    # }
    def test_observation_from_shogi_classifies(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        obs = sa.observation_from_shogi(AFTER_7G7F, ["7g7f"], anchor_distance=3, coverage_visits=10)
        decision = bt.classify(territory, obs, bt.FamiliarityPolicy())
        self.assertIs(decision.state, bt.TerritoryState.ROUTE)

    # {
    #   "責務": {"test_opening_provider_source": "OpeningProvider の候補を合法手の中で最初のものとして返すことを確かめる"},
    #   "処理": ["候補の先頭が合法でない時は次を返す", "未知の局面は None を返す"]
    # }
    def test_opening_provider_source(self) -> None:
        source = sa.OpeningProviderSource(lambda sfen: ["1a1b", "7g7f"], {"p1": START_SFEN})
        self.assertEqual(source.select_move("p1", ["7g7f"]), "7g7f")
        self.assertIsNone(source.select_move("unknown", ["7g7f"]))


if __name__ == "__main__":
    unittest.main()
