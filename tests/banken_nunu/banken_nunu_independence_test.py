"""番犬ヌーヌーのゲーム非依存境界の検査（#202 の完了条件 10）。

コア（縄張り判定・専門モデル・生成計画・Recipe・着手器・benchmark）が将棋の部品に依存しないことを、
抽象構文木（AST）の検査と、将棋以外（オセロ風の文字列の局面）の縄張りでの実行で確かめる。標準ライブラリのみ。
"""

from __future__ import annotations

import ast
import sys
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TOOLS = REPO / "tools" / "banken_nunu"
sys.path.insert(0, str(TOOLS))

import banken_nunu_territory as bt  # noqa: E402
import engine as eng  # noqa: E402
import specialist as sp  # noqa: E402

# ゲームに依存する部品（将棋の adapter・C++ 接続・対局 runner）。コアはこれを import しない。
GAME_SPECIFIC_MODULES = frozenset(
    {"shogi_adapter", "registry_bridge", "usi_match", "opening_provider", "usi_engine"}
)
# コアのファイル。新しいモジュールを足したら、ここにも足す。
CORE_MODULES = (
    "banken_nunu_territory.py",
    "anchor_selfplay.py",
    "specialist.py",
    "territory_recipe.py",
    "package.py",
    "engine.py",
    "benchmark.py",
)
# 将棋固有の識別子の断片（小文字で比べる）。
GAME_SPECIFIC_FRAGMENTS = ("sfen", "shogi", "usi")
# 機械 ID の既定値（kadoka.shogi.banken_nunu）は命名の決まりであり、依存ではない。
ALLOWED_LITERALS = frozenset({"kadoka.shogi.banken_nunu"})


class _FirstLegal:
    # {
    #   "責務": {"_FirstLegal": "合法手の先頭を返す、ゲーム非依存の fallback の着手源（検査用）"},
    #   "処理": ["合法手が空なら None を返す", "先頭の着手を返す"]
    # }
    def select_move(self, position_id: str, legal_moves):
        return legal_moves[0] if legal_moves else None


# ゲーム非依存の境界を、構文木の検査と将棋以外の縄張りの実行で確かめる。
# {
#   "責務": {"GameIndependenceTest": "コアが将棋の部品に依存しないことと、将棋以外の縄張りで動くことを検査する"},
#   "補足": ["検査は静的（構文木）と実行の 2 種類で行う"]
# }
class GameIndependenceTest(unittest.TestCase):
    # {
    #   "責務": {"_identifiers": "モジュールの構文木から、識別子・属性名・import 名・文字列の定数を集める"},
    #   "引数": {"path": "検査する Python ファイル"},
    #   "戻り値": {"names": "出現した名前の集合（文字列の定数は除く）", "literals": "文字列の定数の集合"}
    # }
    def _identifiers(self, path: Path) -> tuple[set[str], set[str]]:
        tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
        names: set[str] = set()
        literals: set[str] = set()
        for node in ast.walk(tree):
            if isinstance(node, ast.Name):
                names.add(node.id)
            elif isinstance(node, ast.Attribute):
                names.add(node.attr)
            elif isinstance(node, ast.arg):
                names.add(node.arg)
            elif isinstance(node, (ast.FunctionDef, ast.ClassDef)):
                names.add(node.name)
            elif isinstance(node, ast.Import):
                names.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom) and node.module:
                names.add(node.module.split(".")[0])
            elif isinstance(node, ast.Constant) and isinstance(node.value, str):
                literals.add(node.value)
        return names, literals

    # {
    #   "責務": {"test_core_does_not_import_game_adapters": "コアが将棋の adapter や C++ 接続を import しないことを確かめる"},
    #   "処理": ["各コアのファイルの import 名を集める", "GAME_SPECIFIC_MODULES と重なれば失敗にする"]
    # }
    def test_core_does_not_import_game_adapters(self) -> None:
        for filename in CORE_MODULES:
            names, _literals = self._identifiers(TOOLS / filename)
            self.assertFalse(
                names & GAME_SPECIFIC_MODULES,
                f"{filename} が将棋固有の部品に依存しています: {sorted(names & GAME_SPECIFIC_MODULES)}",
            )

    # {
    #   "責務": {"test_core_has_no_game_specific_identifiers": "コアの識別子に将棋固有の断片（sfen・shogi・usi）が無いことを確かめる"},
    #   "処理": ["各コアの識別子と文字列の定数を集める", "許可した機械 ID を除いて断片を探す"]
    # }
    def test_core_has_no_game_specific_identifiers(self) -> None:
        for filename in CORE_MODULES:
            names, literals = self._identifiers(TOOLS / filename)
            for name in names:
                lowered = name.lower()
                for fragment in GAME_SPECIFIC_FRAGMENTS:
                    self.assertNotIn(fragment, lowered, f"{filename} の識別子 {name} に将棋固有の断片があります")
            for literal in literals - ALLOWED_LITERALS:
                for fragment in GAME_SPECIFIC_FRAGMENTS:
                    # 空白を含む文は説明文なので対象外にし、識別子・ID の形の文字列だけを見る
                    if not any(ch.isspace() for ch in literal) and fragment in literal.lower():
                        self.fail(f"{filename} の文字列 {literal!r} に将棋固有の断片があります")

    # {
    #   "責務": {"test_non_shogi_territory_runs_end_to_end": "将棋以外（オセロ風の局面文字列）の縄張りで、状態遷移と着手が働くことを確かめる"},
    #   "処理": [
    #     "正規経路の途中は ROUTE、anchor は IN_TERRITORY になることを見る",
    #     "近い逸脱は NEAR_TERRITORY、遠い逸脱は OUT_OF_TERRITORY になることを見る",
    #     "専門モデルの候補を使い、OUT では fallback を使って使用率が増えることを見る"
    #   ]
    # }
    def test_non_shogi_territory_runs_end_to_end(self) -> None:
        territory = bt.OpeningTerritory(
            territory_id="othello_f5_f6",
            game_id="othello",
            ruleset="standard_8x8",
            canonical_routes=(("f5", "f6", "e6"),),
            anchor_positions=("othello:A3",),
            allowed_variations=(("f5", "d6"),),
            max_opening_ply=3,
        )
        self.assertEqual(territory.game_id, "othello")

        Obs = bt.Observation
        tracker = bt.TerritoryTracker(territory)
        states = [
            tracker.observe(Obs("othello:P1", ("f5",), 3, 0)).state,
            tracker.observe(Obs("othello:A3", ("f5", "f6", "e6"), 0, 20)).state,
        ]
        self.assertEqual(states, [bt.TerritoryState.ROUTE, bt.TerritoryState.IN_TERRITORY])

        near = bt.TerritoryTracker(territory).observe(Obs("othello:X1", ("f5", "f4"), 1, 12))
        self.assertIs(near.state, bt.TerritoryState.NEAR_TERRITORY)
        far = bt.TerritoryTracker(territory).observe(Obs("othello:X2", ("f5", "f4", "c3"), 4, 0))
        self.assertIs(far.state, bt.TerritoryState.OUT_OF_TERRITORY)

        specialist = sp.FrequencySpecialist()
        specialist.fit([("othello:P1", "f6"), ("othello:P1", "f6"), ("othello:P1", "d6")])
        game = eng.BankenNunuEngine(territory, specialist, _FirstLegal(), None)
        first = game.select(Obs("othello:P1", ("f5",), 3, 0), ["d6", "f6"])
        self.assertEqual(first.move, "f6")
        self.assertFalse(first.fallback_used)
        second = game.select(Obs("othello:X2", ("f5", "f4", "c3"), 4, 0), ["d6", "f6"])
        self.assertTrue(second.fallback_used)
        self.assertAlmostEqual(game.fallback_usage_rate(), 0.5)


if __name__ == "__main__":
    unittest.main()
