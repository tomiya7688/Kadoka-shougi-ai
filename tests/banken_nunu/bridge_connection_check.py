"""番犬ヌーヌーの未接続部分（#202）の Python 側の接続を検査する。

実行ファイル kadoka_banken_nunu_bridge を引数で受け取り、定跡候補・Dataset 登録・Model 登録を実際に往復させる。
あわせて、anchor 起点の生成計画を usi_match の対局 runner へ渡す接続を、対局エンジンを使わずに検査する。
使い方: python3 bridge_connection_check.py <kadoka_banken_nunu_bridge の実行ファイル>（CTest の banken_nunu_bridge_integration から呼ぶ）
"""

from __future__ import annotations

import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "banken_nunu"))
sys.path.insert(0, str(REPO / "tools" / "usi_match"))

import anchor_selfplay as asp  # noqa: E402
import package as pkg  # noqa: E402
import registry_bridge as rb  # noqa: E402
import shogi_adapter as sa  # noqa: E402
import usi_match as um  # noqa: E402

START_SFEN = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1"
HASH = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

# 実行ファイルの場所（CTest から引数で渡される）。
BINARY: Path = Path("")


# {
#   "責務": {"BankenNunuBridgeIntegrationTest": "C++ の部品へ接続した結果が仕様どおり往復することを確かめる"},
#   "補足": ["期待値は手計算で書く（平手の 7g7f と 2g2f は合法、7g7e は不正）"]
# }
class BankenNunuBridgeIntegrationTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリを作る"},
    #   "副作用": ["一時ディレクトリを作る（tearDown で消す）"]
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    # {
    #   "責務": {"tearDown": "一時ディレクトリを消す"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"test_opening_provider_round_trip": "定跡候補を C++ の OpeningProvider から取り出し、OpeningProviderSource で最初の合法手を選ぶ"},
    #   "処理": ["2 候補の定跡行を書く", "問い合わせて候補を確かめる", "信頼度の高い順の provider を OpeningProviderSource に入れる", "合法手だけから 7g7f を選ぶ"]
    # }
    def test_opening_provider_round_trip(self) -> None:
        book = self.tmp / "book.tsv"
        pid = sa.sfen_position_id(START_SFEN)
        book.write_text(
            f"{pid}\t{START_SFEN}\t7g7f\t0.5\t1\n{pid}\t{START_SFEN}\t2g2f\t0.9\t1\n",
            encoding="utf-8",
        )
        with rb.OpeningBridge(BINARY, book) as bridge:
            found = bridge.candidates(pid)
            self.assertEqual(sorted(found), [("2g2f", 0.9, 1.0), ("7g7f", 0.5, 1.0)])
            self.assertEqual(bridge.candidates("unknown-position"), [])
            provider = rb.opening_provider_from_bridge(bridge)
            self.assertEqual(list(provider(START_SFEN)), ["2g2f", "7g7f"])
            source = sa.OpeningProviderSource(provider, {pid: START_SFEN})
            self.assertEqual(source.select_move(pid, ["7g7f", "6g6f"]), "7g7f")
            self.assertIsNone(source.select_move(pid, ["6g6f"]))

    # {
    #   "責務": {"test_register_recipe": "territory_recipe の結果を Dataset Registry へ登録し、同じ内容の再登録を行わないことを確かめる"},
    #   "処理": ["Recipe の辞書を作る", "1 回目は added、2 回目は exists になることを確かめる"]
    # }
    def test_register_recipe(self) -> None:
        registry = self.tmp / "datasets"
        recipe = {
            "machine_id": "kadoka.shogi.banken_nunu",
            "territory_id": "territory-test",
            "admitted_count": 3,
            "sources": {"self": 3},
            "deviation_buckets": {},
            "rejected": {},
            "max_per_game": 2,
            "external_approved": False,
        }
        self.assertTrue(rb.register_recipe(BINARY, registry, recipe, "2026-12-18T00:00:00Z", "Apache-2.0"))
        self.assertFalse(rb.register_recipe(BINARY, registry, recipe, "2026-12-18T00:00:00Z", "Apache-2.0"))
        self.assertEqual(len(list(registry.iterdir())), 1)

    # {
    #   "責務": {"test_register_package": "BankenNunuPackage を Model Registry へ登録し、同版の内容違いを拒否することを確かめる"},
    #   "処理": ["パッケージを作って保存する", "登録と同内容の再登録を確かめる", "同じ版で内容が違う時に拒否されることを確かめる"]
    # }
    def test_register_package(self) -> None:
        sections = {name: {} for name in pkg.PACKAGE_SECTIONS}
        package = pkg.build_package(sections)
        artifact = self.tmp / "package.json"
        pkg.write_package(package, artifact)
        registry = self.tmp / "models"
        args = dict(
            binary=BINARY,
            registry_dir=registry,
            artifact=artifact,
            model_version="1",
            source_reference="banken-nunu-test",
            license_text="Apache-2.0",
            runtime_id="cpu",
            min_memory_mb=256,
            min_threads=1,
        )
        self.assertTrue(rb.register_package(**args))
        self.assertFalse(rb.register_package(**args))
        args["min_threads"] = 2
        with self.assertRaises(RuntimeError):
            rb.register_package(**args)


# {
#   "責務": {"AnchorRunnerConnectionTest": "anchor 起点の生成計画が usi_match の対局 runner の開始局面として使われることを確かめる"},
#   "補足": ["対局エンジンは使わず、play_game を差し替えて開始局面の受け渡しだけを検査する"]
# }
class AnchorRunnerConnectionTest(unittest.TestCase):
    # {
    #   "責務": {"setUp": "一時ディレクトリを作る"},
    #   "副作用": ["一時ディレクトリを作る（tearDown で消す）"]
    # }
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)

    # {
    #   "責務": {"tearDown": "一時ディレクトリを消す"}
    # }
    def tearDown(self) -> None:
        self._tmp.cleanup()

    # {
    #   "責務": {"_territory": "テスト用の縄張りを作る"},
    #   "戻り値": {"territory": "7g7f 3c3d を正規経路とする縄張り"}
    # }
    def _territory(self):
        return sa.territory_from_spec(
            {
                "territory_id": "territory-test",
                "ruleset": "test",
                "canonical_routes": [["7g7f", "3c3d"]],
                "anchor_sfens": [START_SFEN],
                "allowed_variations": [],
                "max_opening_ply": 4,
            }
        )

    # {
    #   "責務": {"test_openings_for_runner": "anchor 起点は経路、初期局面起点は None になることを確かめる"},
    #   "処理": ["生成計画を作る", "経路を変換する", "経路が無い・縄張りに合わない時は拒否する"]
    # }
    def test_openings_for_runner(self) -> None:
        territory = self._territory()
        plan = asp.build_generation_plan(territory, base_seed=1, total_games=4, anchor_start_percent=50)
        anchor = territory.anchor_positions[0]
        openings = asp.openings_for_runner(plan, territory, {anchor: ("7g7f", "3c3d")})
        self.assertEqual(openings, [["7g7f", "3c3d"], ["7g7f", "3c3d"], None, None])
        with self.assertRaises(ValueError):
            asp.openings_for_runner(plan, territory, {})
        with self.assertRaises(ValueError):
            asp.openings_for_runner(plan, territory, {anchor: ("2g2f",)})

    # {
    #   "責務": {"test_run_pair_uses_fixed_opening": "run_pair が指定された開始局面を両方の局で使うことを確かめる"},
    #   "処理": ["play_game を差し替えて開始局面を記録する", "同じ開始局面が 2 局に渡ることを確かめる"]
    # }
    def test_run_pair_uses_fixed_opening(self) -> None:
        seen: list[tuple[int, list[str] | None]] = []

        def fake_play_game(cfg, game_no, opening_idx, a_is_black, opening, rng, out_dir, abort):  # noqa: ANN001
            seen.append((game_no, None if opening is None else list(opening)))
            return {"game": game_no, "opening": opening_idx}, list(opening or [])

        with mock.patch.object(um, "play_game", fake_play_game):
            records = um.run_pair({"match": {"seed": 1}}, 0, str(self.tmp), lambda rec: None, threading.Event(), ["7g7f", "3c3d"])
        self.assertEqual(seen, [(0, ["7g7f", "3c3d"]), (1, ["7g7f", "3c3d"])])
        self.assertEqual(len(records), 2)

    # {
    #   "責務": {"test_run_match_rejects_wrong_openings": "開始局面の数がペア数と違う時は対局を始める前に拒否する"},
    #   "処理": ["ペア数 2 の設定に開始局面を 1 つだけ渡す", "ConfigError になることを確かめる"]
    # }
    def test_run_match_rejects_wrong_openings(self) -> None:
        cfg = {"match": {"games": 4, "seed": 1}}
        with self.assertRaises(um.ConfigError):
            um.run_match(cfg, str(self.tmp / "out"), 1, [["7g7f"]])


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.stderr.write("usage: bridge_connection_check.py <kadoka_banken_nunu_bridge>\n")
        raise SystemExit(2)
    BINARY = Path(sys.argv[1])
    sys.argv = [sys.argv[0]]
    unittest.main()
