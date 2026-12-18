"""DCFR の割引指数の計測表（namida_golem_dcfr_sweep の出力）を集計する。

入力: タブ区切りの行（ゲーム・更新規則・alpha・beta・gamma・反復数・ノード訪問数・搾取可能性）。
出力: 設定ごとの「セルごとの最良に対する比」の幾何平均と、ゲームごとの最良の設定。
セル = (ゲーム, 反復数)。比で測るのは、ゲームごとに搾取可能性の桁が違うため（#309）。
"""

from __future__ import annotations

import math
import sys
from collections import defaultdict

FLOOR = 1e-6  # 搾取可能性の床。これ未満は収束済みとして同じとみなす（#309）


# {
#   "責務": {"read_rows": "計測表を読み、セルごとの設定別の搾取可能性にする"},
#   "処理": ["各行を分解する", "(ゲーム, 反復数) をキーに、(更新規則, alpha, beta, gamma) の搾取可能性を集める"],
#   "引数": {"paths": "計測表のファイルパスの一覧"},
#   "戻り値": {"cells": "{(game, iterations): {config: exploitability}}"}
# }
def read_rows(paths: list[str]) -> dict:
    cells: dict = defaultdict(dict)
    for path in paths:
        with open(path, encoding="utf-8") as handle:
            for line in handle:
                parts = line.rstrip("\n").split("\t")
                if len(parts) != 8:
                    continue
                game, label, alpha, beta, gamma, iterations, _visits, exploitability = parts
                config = (label, float(alpha), float(beta), float(gamma))
                if label != "dcfr":
                    config = (label, 0.0, 0.0, 0.0)
                cells[(game, int(iterations))][config] = float(exploitability)
    return cells


# {
#   "責務": {"geometric_scores": "設定ごとに、セルの最良に対する比の幾何平均を求める"},
#   "処理": ["セルごとに最良（床以上）を求める", "比 = max(値, 床) / 最良 の対数を平均して指数に戻す"],
#   "引数": {"cells": "read_rows の結果", "games": "対象のゲーム名。None なら全部", "floor": "搾取可能性の床"},
#   "戻り値": {"scores": "{config: 幾何平均の比。1 が最良}"}
# }
def geometric_scores(cells: dict, games: set | None = None, floor: float = FLOOR) -> dict:
    logs: dict = defaultdict(list)
    for (game, _iterations), table in cells.items():
        if games is not None and game not in games:
            continue
        best = max(min(table.values()), floor)
        for config, value in table.items():
            logs[config].append(math.log(max(value, floor) / best))
    return {config: math.exp(sum(v) / len(v)) for config, v in logs.items()}


# {
#   "責務": {"leave_one_out": "ゲームを1つ除いた残りで最良の設定を選び、除いたゲームでの成績を採択値と比べる"},
#   "処理": ["各ゲームを除外して幾何平均の最良を選ぶ", "除外したゲームでの、選んだ設定・採択値・参照値の幾何平均を書く"],
#   "引数": {"cells": "read_rows の結果"},
#   "戻り値": [],
#   "副作用": {"標準出力": "表を書く"},
#   "補足": ["選んだゲームで評価すると有利になるため、設定の選択に使っていないゲームで比べる（#309）"]
# }
def leave_one_out(cells: dict) -> None:
    games = sorted({game for game, _ in cells})
    adopted = ("dcfr", 3.0, -0.5, 2.0)
    print("ゲーム1つ除外の検証（選択に使わなかったゲームでの幾何平均、1 が最良）:")
    wins = 0
    for held in games:
        scores = geometric_scores(cells, set(games) - {held})
        chosen = min(scores, key=scores.get)
        held_scores = geometric_scores(cells, {held})
        better = held_scores[chosen] < held_scores[adopted]
        wins += 1 if better else 0
        print(f"  除外 {held}: 選択 {chosen} -> {held_scores[chosen]:.3f} / 採択 {held_scores[adopted]:.3f}")
    print(f"  選択した設定が採択値より良かったゲーム: {wins}/{len(games)}")


# {
#   "責務": {"main": "集計を表示する"},
#   "処理": ["全ゲームの幾何平均の上位と、採択値・参照値の順位を書く", "ゲームごとの最良を書く"],
#   "引数": {"argv": "計測表のパス"},
#   "戻り値": {"code": "0"},
#   "副作用": {"標準出力": "集計を書く"}
# }
def main(argv: list[str]) -> int:
    cells = read_rows(argv)
    scores = geometric_scores(cells)
    leave_one_out(cells)
    ranked = sorted(scores, key=scores.get)
    adopted = ("dcfr", 3.0, -0.5, 2.0)
    reference = ("dcfr", 1.5, 0.0, 2.0)
    print("全セルの幾何平均（1 が最良）上位:")
    for config in ranked[:8]:
        print(f"  {config}: {scores[config]:.3f}")
    for name, config in (("採択", adopted), ("参照", reference), ("plus", ("plus", 0.0, 0.0, 0.0))):
        print(f"{name} {config}: {scores[config]:.3f} 順位 {ranked.index(config) + 1}/{len(ranked)}")
    games = sorted({game for game, _ in cells})
    print("ゲーム別（そのゲームの全セル）の最良と、採択値・参照値の幾何平均:")
    for game in games:
        per_game = geometric_scores(cells, {game})
        order = sorted(per_game, key=per_game.get)
        print(
            f"  {game}: 最良 {order[0]} {per_game[order[0]]:.3f}"
            f" / 採択 {per_game[adopted]:.3f}（{order.index(adopted) + 1}位）"
            f" / 参照 {per_game[reference]:.3f}（{order.index(reference) + 1}位）"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
