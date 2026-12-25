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


# {
#   "責務": "同一条件の基準（未学習）と候補の指標を比べ、固有目的の改善を判定する",
#   "処理": ["両方の defense_metrics を求める", "敗率の減少量と安全な勝ち切り率の増加量を求める",
#           "閾値が両方指定された時だけ改善の可否を決める", "閾値が未指定なら判定を保留にする"],
#   "引数": {
#     "baseline_games": "未学習評価の対局記録の list",
#     "candidate_games": "候補の対局記録の list（同一条件で得たもの）",
#     "min_loss_rate_drop": "改善とみなす敗率の減少量の下限（小数）。None は判定保留。仮の値ではなく実測後に定義（#72）",
#     "min_safe_win_rate_gain": "改善とみなす安全な勝ち切り率の増加量の下限（小数）。None は判定保留。実測後に定義（#72）",
#     "major_cp": "major blunder とみなす悪化量の下限（既定 300）。仮の値、実測後に定義（#72）",
#     "catastrophic_cp": "catastrophic とみなす悪化量の下限（既定 1000）。仮の値、実測後に定義（#72）"
#   },
#   "戻り値": "baseline・candidate の指標、差分 delta、verdict（改善／非改善／判定保留）を含む dict",
#   "エラー": "入力や引数が不正な場合 ValueError（defense_metrics から伝播する）。閾値が負の場合も ValueError",
#   "補足": ["差分が None（勝ちや負けが 0 件）の指標は判定に使わず、判定保留にする",
#           "既存制約（採用条件の「既存制約」）は仕様が未定のため、この関数では判定に含めない（#72）"]
# }
def compare_metrics(
    baseline_games: list[dict[str, Any]],
    candidate_games: list[dict[str, Any]],
    min_loss_rate_drop: float | None,
    min_safe_win_rate_gain: float | None,
    major_cp: int = DEFAULT_MAJOR_CP,
    catastrophic_cp: int = DEFAULT_CATASTROPHIC_CP,
) -> dict[str, Any]:
    # 閾値は指定された時だけ検査する（None は判定保留）
    for name, value in (("min_loss_rate_drop", min_loss_rate_drop),
                        ("min_safe_win_rate_gain", min_safe_win_rate_gain)):
        if value is None:
            continue
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"{name} は数値または None である必要があります: {value!r}")
        if value < 0:
            raise ValueError(f"{name} は 0 以上である必要があります: {value!r}")

    base = defense_metrics(baseline_games, major_cp=major_cp, catastrophic_cp=catastrophic_cp)
    cand = defense_metrics(candidate_games, major_cp=major_cp, catastrophic_cp=catastrophic_cp)

    # 敗率は下がるほど良く、安全な勝ち切り率は上がるほど良い（差分は改善の向きで正が良い）
    loss_drop = base["loss_rate"] - cand["loss_rate"]
    if base["safe_win_rate"] is None or cand["safe_win_rate"] is None:
        safe_gain = None
    else:
        safe_gain = cand["safe_win_rate"] - base["safe_win_rate"]

    # 閾値が無い、または差分が求められない時は判定を保留にする
    if min_loss_rate_drop is None or min_safe_win_rate_gain is None or safe_gain is None:
        verdict = "判定保留"
    elif loss_drop >= min_loss_rate_drop and safe_gain >= min_safe_win_rate_gain:
        verdict = "改善"
    else:
        verdict = "非改善"

    return {
        "baseline": base,
        "candidate": cand,
        "delta": {"loss_rate_drop": loss_drop, "safe_win_rate_gain": safe_gain},
        "verdict": verdict,
    }


# {
#   "責務": "compare_metrics の結果を、判定表の Markdown にして返す",
#   "処理": ["compare_metrics で判定を求める", "基準・候補・差分を 1 つの表にする", "判定結果を表の下に書く"],
#   "引数": {
#     "baseline_games": "未学習評価の対局記録の list",
#     "candidate_games": "候補の対局記録の list",
#     "min_loss_rate_drop": "敗率の減少量の下限。None は判定保留（実測後に定義。#72）",
#     "min_safe_win_rate_gain": "安全な勝ち切り率の増加量の下限。None は判定保留（実測後に定義。#72）",
#     "major_cp": "major blunder とみなす悪化量の下限（既定 300）。仮の値、実測後に定義（#72）",
#     "catastrophic_cp": "catastrophic とみなす悪化量の下限（既定 1000）。仮の値、実測後に定義（#72）"
#   },
#   "戻り値": "見出しと判定表を含む str",
#   "エラー": "compare_metrics から伝播する ValueError",
#   "補足": ["差分が None の時と None の指標は「-」と書く"]
# }
def comparison_report(
    baseline_games: list[dict[str, Any]],
    candidate_games: list[dict[str, Any]],
    min_loss_rate_drop: float | None,
    min_safe_win_rate_gain: float | None,
    major_cp: int = DEFAULT_MAJOR_CP,
    catastrophic_cp: int = DEFAULT_CATASTROPHIC_CP,
) -> str:
    result = compare_metrics(
        baseline_games, candidate_games, min_loss_rate_drop, min_safe_win_rate_gain,
        major_cp=major_cp, catastrophic_cp=catastrophic_cp,
    )
    base, cand, delta = result["baseline"], result["candidate"], result["delta"]

    # 値が None なら「-」、そうでなければ指定桁の小数にする
    def _fmt(value: Any, digits: int = 4) -> str:
        return "-" if value is None else f"{value:.{digits}f}"

    lines = [
        "## 防御性能 改善判定（未学習評価との比較）",
        "",
        f"判定: {result['verdict']} / 敗率の減少量の下限: {_fmt(min_loss_rate_drop)} / "
        f"安全な勝ち切り率の増加量の下限: {_fmt(min_safe_win_rate_gain)}",
        "",
        "| 指標 | 基準 | 候補 | 差分（改善の向き） |",
        "| --- | --- | --- | --- |",
        f"| n_games | {base['n_games']} | {cand['n_games']} | - |",
        f"| loss_rate | {_fmt(base['loss_rate'])} | {_fmt(cand['loss_rate'])} | {_fmt(delta['loss_rate_drop'])} |",
        f"| safe_win_rate | {_fmt(base['safe_win_rate'])} | {_fmt(cand['safe_win_rate'])} | {_fmt(delta['safe_win_rate_gain'])} |",
        f"| major_blunder_rate | {_fmt(base['major_blunder_rate'])} | {_fmt(cand['major_blunder_rate'])} | - |",
        f"| catastrophic_rate | {_fmt(base['catastrophic_rate'])} | {_fmt(cand['catastrophic_rate'])} | - |",
        "",
    ]
    return "\n".join(lines)
