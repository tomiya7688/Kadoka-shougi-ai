#!/usr/bin/env python3
"""防御性能 Metrics v1（標準ライブラリのみ）。

対局記録の list から、評価対象 AI の防御性能を 4 指標（major_blunder_rate / catastrophic_rate /
survival_length / draw_rate）と補助指標（loss_rate / safe_win_rate）と n_games にまとめる。
Markdown 表の集計レポートも返す。

使い方:
  from defense_metrics import defense_metrics, aggregate_report
  metrics = defense_metrics(games, major_cp=300, catastrophic_cp=1000)
  print(aggregate_report(games))

1件の対局記録: {"result": "win" | "loss" | "draw", "plies": 整数, "eval_drops": [整数cp, ...]}
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "対局記録から防御性能の 4 指標・補助指標と Markdown 集計レポートを作る（モジュール全体）",
#   "処理": ["対局記録を検査して正規化する", "指標を計算する", "表形式のレポートを組み立てる"],
#   "引数": "なし（公開関数 defense_metrics と aggregate_report に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["標準ライブラリのみを使う", "既存ファイルは変更しない"]
# }
from __future__ import annotations

from typing import Any

DEFAULT_MAJOR_CP = 300  # 仮の値、実測後に定義（#72）
DEFAULT_CATASTROPHIC_CP = 1000  # 仮の値、実測後に定義（#72）
VALID_RESULTS = ("win", "loss", "draw")


# {
#   "責務": "対局記録 1 件の形式を検査し、評価値の悪化量を整形して返す",
#   "処理": ["dict であることと result の値を確認する", "plies が 0 以上の int であることを確認する",
#           "eval_drops が list で各要素が int であることを確認する", "負の悪化量を 0 に丸める"],
#   "引数": {"game": "対局記録 1 件", "index": "list 内の位置（エラー文に使う）"},
#   "戻り値": "(result, plies, 丸め後の悪化量 list) のタプル",
#   "エラー": "形式が不正な場合 ValueError",
#   "補足": ["bool は int として扱わない"]
# }
def _normalize_game(game: Any, index: int) -> tuple[str, int, list[int]]:
    # 対局記録が dict であることを確認する
    if not isinstance(game, dict):
        raise ValueError(f"games[{index}] は dict である必要があります: {type(game).__name__}")
    # 勝敗の値を確認する
    result = game.get("result")
    if result not in VALID_RESULTS:
        raise ValueError(f"games[{index}].result は {VALID_RESULTS} のいずれかです: {result!r}")
    # 手数が 0 以上の整数であることを確認する（bool は除外）
    plies = game.get("plies")
    if isinstance(plies, bool) or not isinstance(plies, int) or plies < 0:
        raise ValueError(f"games[{index}].plies は 0 以上の整数である必要があります: {plies!r}")
    # 悪化量が list で、各要素が整数であることを確認する
    drops = game.get("eval_drops")
    if not isinstance(drops, list):
        raise ValueError(f"games[{index}].eval_drops は list である必要があります: {type(drops).__name__}")
    clipped: list[int] = []
    for j, drop in enumerate(drops):
        if isinstance(drop, bool) or not isinstance(drop, int):
            raise ValueError(f"games[{index}].eval_drops[{j}] は整数である必要があります: {drop!r}")
        # 悪化していない手（負の値）は 0 に丸める
        clipped.append(max(drop, 0))
    return result, plies, clipped


# {
#   "責務": "しきい値引数が 0 以上の整数であることを確認する",
#   "処理": ["bool を除く int であることを確認する", "0 未満の値を弾く"],
#   "引数": {"name": "引数名（エラー文に使う）", "value": "しきい値"},
#   "戻り値": "なし（不正な場合は例外を送出する）",
#   "エラー": "整数でない場合または 0 未満の場合 ValueError",
#   "補足": ["cp は整数の評価値単位", "負のしきい値は全手を悪手と数えてしまうため拒否する"]
# }
def _check_threshold(name: str, value: Any) -> None:
    # bool を含めて整数でない値を弾く
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError(f"{name} は整数である必要があります: {value!r}")
    # 負のしきい値は意味を持たないので弾く
    if value < 0:
        raise ValueError(f"{name} は 0 以上である必要があります: {value!r}")


# {
#   "責務": "対局記録の list から防御性能の 4 指標・補助指標と n_games を計算する",
#   "処理": ["games が list であることと各対局の形式を検査する", "全手の悪化量から major_blunder_rate を求める",
#           "catastrophic を含む対局の割合を catastrophic_rate として求める",
#           "負けた対局の平均手数を survival_length として求める", "引き分けの割合を draw_rate として求める",
#           "負けの割合を loss_rate として求める", "勝ちの対局のうち major を含まない割合を safe_win_rate として求める"],
#   "引数": {
#     "games": "対局記録の list",
#     "major_cp": "major blunder とみなす悪化量の下限（既定 300）。仮の値、実測後に定義（#72）",
#     "catastrophic_cp": "catastrophic とみなす悪化量の下限（既定 1000）。仮の値、実測後に定義（#72）"
#   },
#   "戻り値": "n_games, major_blunder_rate, catastrophic_rate, survival_length, draw_rate, loss_rate, safe_win_rate を含む dict（割合は小数）",
#   "エラー": "入力や引数が不正な場合 ValueError",
#   "補足": ["手数 0 や対局 0 件の割合は 0.0", "負けが 0 件の survival_length は None",
#           "勝ちが 0 件の safe_win_rate は None（仮の扱い、実測後に定義。#72）"]
# }
def defense_metrics(
    games: list[dict[str, Any]],
    major_cp: int = DEFAULT_MAJOR_CP,
    catastrophic_cp: int = DEFAULT_CATASTROPHIC_CP,
) -> dict[str, Any]:
    # games と引数を検査する
    if not isinstance(games, list):
        raise ValueError(f"games は list である必要があります: {type(games).__name__}")
    _check_threshold("major_cp", major_cp)
    _check_threshold("catastrophic_cp", catastrophic_cp)

    # 各対局を正規化して集計の材料にする
    normalized = [_normalize_game(game, i) for i, game in enumerate(games)]

    total_moves = 0
    major_moves = 0
    catastrophic_games = 0
    loss_plies: list[int] = []
    draw_games = 0
    win_games = 0
    safe_win_games = 0
    for result, plies, drops in normalized:
        total_moves += len(drops)
        major_moves += sum(1 for d in drops if d >= major_cp)
        # 1 手でも catastrophic の手があれば、その対局を 1 件として数える
        if any(d >= catastrophic_cp for d in drops):
            catastrophic_games += 1
        if result == "loss":
            loss_plies.append(plies)
        if result == "draw":
            draw_games += 1
        if result == "win":
            win_games += 1
            # 勝ちの対局で major を含まないものを安全な勝ちとして数える
            if not any(d >= major_cp for d in drops):
                safe_win_games += 1

    n_games = len(normalized)
    # 手が 0 件または対局が 0 件のときは割合を 0.0 とする
    major_rate = major_moves / total_moves if total_moves else 0.0
    catastrophic_rate = catastrophic_games / n_games if n_games else 0.0
    survival = sum(loss_plies) / len(loss_plies) if loss_plies else None
    draw_rate = draw_games / n_games if n_games else 0.0
    loss_rate = len(loss_plies) / n_games if n_games else 0.0
    # 勝ちが 0 件のときは安全な勝ち切り率を求められないので None とする
    safe_win_rate = safe_win_games / win_games if win_games else None

    return {
        "n_games": n_games,
        "major_blunder_rate": major_rate,
        "catastrophic_rate": catastrophic_rate,
        "survival_length": survival,
        "draw_rate": draw_rate,
        "loss_rate": loss_rate,
        "safe_win_rate": safe_win_rate,
    }


# {
#   "責務": "防御性能の指標を見出し付きの Markdown 表にして返す",
#   "処理": ["defense_metrics で指標を求める", "survival_length と safe_win_rate が None なら「-」と書く", "割合を小数 4 桁で整形する"],
#   "引数": {
#     "games": "対局記録の list",
#     "major_cp": "major blunder とみなす悪化量の下限（既定 300）。仮の値、実測後に定義（#72）",
#     "catastrophic_cp": "catastrophic とみなす悪化量の下限（既定 1000）。仮の値、実測後に定義（#72）"
#   },
#   "戻り値": "見出しと Markdown 表を含む str",
#   "エラー": "入力や引数が不正な場合 ValueError（defense_metrics から伝播する）",
#   "補足": ["表の指標名は英語の識別子をそのまま使う"]
# }
def aggregate_report(
    games: list[dict[str, Any]],
    major_cp: int = DEFAULT_MAJOR_CP,
    catastrophic_cp: int = DEFAULT_CATASTROPHIC_CP,
) -> str:
    metrics = defense_metrics(games, major_cp=major_cp, catastrophic_cp=catastrophic_cp)
    survival = metrics["survival_length"]
    survival_text = "-" if survival is None else f"{survival:.1f}"
    safe_win = metrics["safe_win_rate"]
    safe_win_text = "-" if safe_win is None else f"{safe_win:.4f}"
    lines = [
        "## 防御性能 Metrics v1",
        "",
        f"対局数: {metrics['n_games']} / major_cp: {major_cp} / catastrophic_cp: {catastrophic_cp}",
        "",
        "| 指標 | 値 |",
        "| --- | --- |",
        f"| n_games | {metrics['n_games']} |",
        f"| major_blunder_rate | {metrics['major_blunder_rate']:.4f} |",
        f"| catastrophic_rate | {metrics['catastrophic_rate']:.4f} |",
        f"| survival_length | {survival_text} |",
        f"| draw_rate | {metrics['draw_rate']:.4f} |",
        f"| loss_rate | {metrics['loss_rate']:.4f} |",
        f"| safe_win_rate | {safe_win_text} |",
        "",
    ]
    return "\n".join(lines)


# 差分を求める指標（n_games は対局数なので含めない）
COMPARED_KEYS = ("major_blunder_rate", "catastrophic_rate", "survival_length", "draw_rate", "loss_rate", "safe_win_rate")


# {
#   "責務": "2 つの防御性能の指標 dict から、指標ごとの差分（candidate − baseline）を求める。改善の判定はしない",
#   "処理": ["両方が dict で必要なキーを持つことを確認する", "各値が None または数値であることを確認する",
#           "両方とも値がある指標だけ差を求め、どちらかが None の指標は None にする"],
#   "引数": {
#     "baseline": "未学習評価など比較の基準とする defense_metrics の戻り値",
#     "candidate": "比べる対象の defense_metrics の戻り値"
#   },
#   "戻り値": "COMPARED_KEYS の各指標について差分（float）または None を入れた dict",
#   "エラー": "dict でない、キーが足りない、値が None か数値でない場合 ValueError",
#   "補足": ["改善の判定（閾値・採用条件）は含まない。閾値は実測後に定義（#72）", "差分の符号の意味（敗率は下がるほど良い等）は呼び出し側が決める"]
# }
def compare_defense_metrics(baseline: dict[str, Any], candidate: dict[str, Any]) -> dict[str, float | None]:
    # 両方が dict で、比べる指標が揃っていることを確認する
    for name, metrics in (("baseline", baseline), ("candidate", candidate)):
        if not isinstance(metrics, dict):
            raise ValueError(f"{name} は dict である必要があります: {type(metrics).__name__}")
        missing = [key for key in COMPARED_KEYS if key not in metrics]
        if missing:
            raise ValueError(f"{name} に指標がありません: {missing}")
        # 値は None か数値（bool は除く）であることを確認する
        for key in COMPARED_KEYS:
            value = metrics[key]
            if value is not None and (isinstance(value, bool) or not isinstance(value, (int, float))):
                raise ValueError(f"{name}.{key} は数値か None である必要があります: {value!r}")

    # 両方に値がある指標だけ差を求める。どちらかが None なら差は None
    diffs: dict[str, float | None] = {}
    for key in COMPARED_KEYS:
        base_value = baseline[key]
        cand_value = candidate[key]
        diffs[key] = None if base_value is None or cand_value is None else float(cand_value) - float(base_value)
    return diffs
