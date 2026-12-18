"""番犬ヌーヌーの adapter・専門モデル・生成計画・Recipe・着手器・パッケージ・benchmark の検査（標準ライブラリのみ）。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))

import anchor_selfplay as asp  # noqa: E402
import banken_nunu_territory as bt  # noqa: E402
import benchmark as bm  # noqa: E402
import engine as eng  # noqa: E402
import package as pkg  # noqa: E402
import shogi_adapter as sa  # noqa: E402
import specialist as sp  # noqa: E402
import territory_recipe as tr  # noqa: E402

START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"


# {
#   "責務": {"BankenNunuModulesTest": "縄張りの周辺部品が仕様どおり動くことを確かめる"},
#   "補足": ["期待値は手計算で書く"]
# }
class BankenNunuModulesTest(unittest.TestCase):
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
            "anchor_sfens": [START_SFEN],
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
    #   "処理": ["不正な着手を拒否する", "仕様から縄張りを作り game_id が shogi になることを見る"]
    # }
    def test_route_and_spec_validation(self) -> None:
        with self.assertRaises(ValueError):
            sa.route_from_usi(["7g7f", "xx"])
        territory = sa.territory_from_spec(self._spec())
        self.assertEqual(territory.game_id, "shogi")
        self.assertEqual(territory.canonical_routes[0], ("7g7f", "3c3d", "2g2f"))
        self.assertEqual(territory.anchor_positions, (sa.sfen_position_id(START_SFEN),))
        spec = self._spec()
        del spec["ruleset"]
        with self.assertRaises(ValueError):
            sa.territory_from_spec(spec)

    # {
    #   "責務": {"test_observation_from_shogi_classifies": "将棋の履歴から作った観測が縄張りの ROUTE になることを確かめる"},
    #   "処理": ["正規経路の 1 手目を渡す", "ROUTE になることを見る"]
    # }
    def test_observation_from_shogi_classifies(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        after_7g7f = "lnsgkgsnl/1r5b1/ppppppppp/9/9/2P6/PP1PPPPPP/1B5R1/LNSGKGSNL w - 2"
        obs = sa.observation_from_shogi(after_7g7f, ["7g7f"], anchor_distance=3, coverage_visits=10)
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

    # {
    #   "責務": {"test_frequency_specialist": "専門モデルが学習した最頻の着手を返し、未学習は None にすることを確かめる"},
    #   "処理": ["3 件を学習する", "最頻の合法手を返す", "同点は辞書順", "未学習と合法手外は None", "復元後も同じ結果になる"]
    # }
    def test_frequency_specialist(self) -> None:
        model = sp.FrequencySpecialist()
        model.fit([("p", "7g7f"), ("p", "2g2f"), ("p", "2g2f")])
        self.assertEqual(model.select_move("p", ["7g7f", "2g2f"]), "2g2f")
        model.fit([("q", "b"), ("q", "a")])
        self.assertEqual(model.select_move("q", ["a", "b"]), "a")
        self.assertIsNone(model.select_move("none", ["a"]))
        self.assertIsNone(model.select_move("p", ["zz"]))
        restored = sp.FrequencySpecialist.from_dict(model.to_dict())
        self.assertEqual(restored.select_move("p", ["7g7f", "2g2f"]), "2g2f")
        self.assertEqual(sp.coverage_from_samples([("p", "a"), ("p", "b")]), {"p": 2})

    # {
    #   "責務": {"test_generation_plan_split": "生成計画が 70% の割合で anchor 起点と初期局面起点に分かれることを確かめる"},
    #   "処理": ["10 件で 7 件と 3 件に分かれる", "anchor 起点は開始局面の識別子を持つ", "同じ入力で同じ計画になる", "seed が重複しない"]
    # }
    def test_generation_plan_split(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        jobs = asp.build_generation_plan(territory, base_seed=7, total_games=10)
        modes = [job["mode"] for job in jobs]
        self.assertEqual(modes.count("anchor_start"), 7)
        self.assertEqual(modes.count("full_game"), 3)
        self.assertEqual(jobs, asp.build_generation_plan(territory, base_seed=7, total_games=10))
        self.assertEqual(len({job["seed"] for job in jobs}), 10)

    # {
    #   "責務": {"test_admission_rejects_and_caps": "不正な provenance・外部データ・同一棋譜の過多を除外することを確かめる"},
    #   "処理": ["正しいレコードを採用する", "provenance 不正を除外する", "外部を承認なしで除外する", "上限を超えた同一棋譜を除外する"]
    # }
    def test_admission_rejects_and_caps(self) -> None:
        good = {"game_id": "g1", "provenance": _prov(), "deviation_ply": -1}
        bad = {"game_id": "g2", "provenance": {"source": "self"}}
        external = {"game_id": "g3", "provenance": _prov(source="external")}
        dup = {"game_id": "g1", "provenance": _prov()}
        result = tr.admit_records([good, bad, external, dup], max_per_game=1)
        self.assertEqual(len(result.admitted), 1)
        self.assertEqual(result.rejected, {"invalid_provenance": 1, "not_admissible": 1, "duplicate_cap": 1})
        approved = tr.admit_records([external], external_approved=True)
        self.assertEqual(len(approved.admitted), 1)

    # {
    #   "責務": {"test_deviation_and_manifest": "逸脱 bucket の件数とマニフェストの内容を確かめる"},
    #   "処理": ["逸脱なしを除く", "bucket ごとに数える", "マニフェストの機械 ID と件数を見る"]
    # }
    def test_deviation_and_manifest(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        records = [
            {"deviation_ply": 3, "in_allowed_variation": True, "punished": False},
            {"deviation_ply": 4, "in_allowed_variation": False, "punished": True},
            {"deviation_ply": 5, "in_allowed_variation": False, "punished": False},
            {"deviation_ply": -1, "in_allowed_variation": False, "punished": False},
        ]
        self.assertEqual(tr.deviation_bucket_counts(records), {"canonical": 1, "counter": 1, "weird": 1})
        admission = tr.AdmissionResult([dict(r, provenance=_prov()) for r in records], {})
        manifest = tr.build_recipe_manifest(territory, admission, max_per_game=50, external_approved=False)
        self.assertEqual(manifest["machine_id"], "kadoka.shogi.banken_nunu")
        self.assertEqual(manifest["admitted_count"], 4)

    # {
    #   "責務": {"test_engine_tracks_and_counts_fallback": "着手器が状態を追い、fallback の使用率を数えることを確かめる"},
    #   "処理": ["正規経路の 1 手で ROUTE を得る", "逸脱で低信頼度の観測を渡し OUT で fallback を使う", "使用率が 0.5 になる"]
    # }
    def test_engine_tracks_and_counts_fallback(self) -> None:
        territory = sa.territory_from_spec(self._spec())
        specialist = sp.FrequencySpecialist()
        specialist.fit([(sa.sfen_position_id(START_SFEN), "7g7f")])
        fallback = _Fixed("1a1b")
        engine = eng.BankenNunuEngine(territory, specialist, fallback, None)
        first = sa.observation_from_shogi(START_SFEN, ["7g7f"], 0, 10)
        self.assertEqual(engine.select(first, ["7g7f", "1a1b"]).source, "specialist")
        off = bt.Observation("zz", ("9i9h",), 9, 0)
        self.assertEqual(engine.select(off, ["7g7f", "1a1b"]).move, "1a1b")
        self.assertEqual(engine.fallback_usage_rate(), 0.5)
        engine.reset()
        self.assertEqual(engine.fallback_usage_rate(), 0.0)

    # {
    #   "責務": {"test_package_validation_and_write": "パッケージの機械 ID・必須節・ファイル書き込みを確かめる"},
    #   "処理": ["節が揃った辞書を作る", "欠けた節を検出する", "一時ディレクトリへ書いて読み戻す"]
    # }
    def test_package_validation_and_write(self) -> None:
        sections = {name: {} for name in pkg.PACKAGE_SECTIONS}
        package = pkg.build_package(sections)
        self.assertEqual(package["machine_id"], "kadoka.shogi.banken_nunu")
        with self.assertRaises(ValueError):
            pkg.build_package({"metadata": {}})
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "package.json"
            pkg.write_package(package, path)
            self.assertEqual(json.loads(path.read_text(encoding="utf-8"))["schema_version"], 1)

    # {
    #   "責務": {"test_benchmark_and_gate": "領域別の勝率・完走率・collapse・昇格判定を確かめる"},
    #   "処理": ["勝率を領域ごとに出す", "完走率を出す", "完走して IN で負けた対局を collapse にする", "CORE の margin を確かめる"]
    # }
    def test_benchmark_and_gate(self) -> None:
        results = [
            {"zone": "IN_TERRITORY", "result": "win", "canonical_completed": True, "last_state": "IN_TERRITORY"},
            {"zone": "IN_TERRITORY", "result": "loss", "canonical_completed": True, "last_state": "IN_TERRITORY"},
            {"zone": "OUT_OF_TERRITORY", "result": "draw", "canonical_completed": False, "last_state": "OUT_OF_TERRITORY"},
        ]
        rates = bm.win_rate_by_zone(results)
        self.assertEqual(rates, {"IN_TERRITORY": 0.5, "OUT_OF_TERRITORY": 0.5})
        self.assertAlmostEqual(bm.canonical_completion_rate(results), 2 / 3)
        self.assertEqual(len(bm.collapse_cases(results)), 1)
        self.assertTrue(bm.supremacy_gate("OUT", 1.0, is_core=False))
        self.assertFalse(bm.supremacy_gate("IN", 5.0, is_core=True))
        self.assertTrue(bm.supremacy_gate("IN", 10.0, is_core=True))
        with self.assertRaises(ValueError):
            bm.win_rate_by_zone([{"zone": "IN", "result": "??"}])


# {
#   "責務": {"_prov": "テスト用の正しい provenance の辞書を作る"},
#   "引数": {"source": "出所"},
#   "戻り値": {"provenance": "必須キーを揃えた辞書"}
# }
def _prov(source: str = "self") -> dict[str, object]:
    return {
        "territory_id": "t_shogi",
        "anchor_id": "a",
        "route_id": "r",
        "generation": 1,
        "opponent": "o",
        "source": source,
        "deviation_ply": -1,
        "territory_state_at_start": "ROUTE",
        "familiarity": 0.5,
        "seed": 1,
        "config_hash": "0" * 64,
    }


# テスト用の固定着手源。
# {
#   "責務": {"_Fixed": "常に同じ着手を返す着手源（テスト用）"},
#   "補足": ["テスト専用"]
# }
class _Fixed:
    # {
    #   "責務": {"__init__": "返す着手を保持する"},
    #   "引数": {"move": "返す着手"}
    # }
    def __init__(self, move: str) -> None:
        self.move = move

    # {
    #   "責務": {"select_move": "保持した着手を返す"},
    #   "引数": {"position_id": "局面（未使用）", "legal_moves": "合法手（未使用）"},
    #   "戻り値": {"move": "保持した着手"}
    # }
    def select_move(self, position_id: str, legal_moves: object) -> str:
        return self.move


if __name__ == "__main__":
    unittest.main()
