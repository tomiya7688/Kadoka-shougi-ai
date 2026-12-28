#!/usr/bin/env python3
"""usi_match の対局結果と解析記録から、かたいやつの昇格を判定する CLI（標準ライブラリのみ）。

相手（層）ごとに 1 つのフォルダを用意し、games.jsonl（usi_match の出力、エンジン a が評価対象）と
analysis.jsonl（analysis_record.py の出力。任意のラベルを追記できる）を置く。

終了コード: promote=0、keep_champion=1、needs_more_games または入力の不備=2。
"""

# {
#   "責務": "usi_match の対局結果を かたいやつ の指標に変換し、相手層ごとの昇格判定とレポートを作る（モジュール全体）",
#   "処理": ["games.jsonl と analysis.jsonl を読む", "評価対象（エンジン a）の手から指標を求める",
#           "相手層ごとに judge_candidate で判定して総合判定にまとめる", "Markdown のレポートを出力する"],
#   "引数": "なし（CLI 引数は main を参照）",
#   "戻り値": "なし",
#   "エラー": "入力の不備は ValueError（CLI では終了コード 2）",
#   "補足": ["閾値の既定値は持たず、駒損と玉の安全度の閾値は必ず指定する", "局面の実行は対象外（依存: #200 Full Engine）"]
# }
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any

# 同じフォルダの katai_profile を読む（python -I でも読めるようにする）
sys.path.insert(0, str(Path(__file__).resolve().parent))
import katai_profile as kp  # noqa: E402

GAMES_FILE_NAME = "games.jsonl"
ANALYSIS_FILE_NAME = "analysis.jsonl"
# 解析記録の必須の数値項目
ANALYSIS_FIELDS = ("eval_before_cp", "eval_after_cp", "material_loss", "king_safety_drop_cp")
# 任意のラベル項目と型。評価対象の手の全部にあるか、全く無いかのどちらかにする
LABEL_FIELDS = ("predicted_badness", "forced_loss", "over_defense")
# 評価器が「安全」とみなす badness の上限（BadMoveEvaluator の SafetySelectionConfig.unsafe_threshold の既定値）
SAFE_BADNESS_THRESHOLD = 0.5
# 下位分位点（対局ごとの最低評価値の下位 10%）
LOWER_QUANTILE = 0.1
EXIT_CODES = {"promote": 0, "keep_champion": 1, "needs_more_games": 2}


# {
#   "責務": "JSON Lines を読み、オブジェクトの list にする",
#   "処理": ["空行を飛ばす", "各行が JSON のオブジェクトか確認する", "1 行も無ければ拒否する"],
#   "引数": {"path": "読むファイル"},
#   "戻り値": "dict の list",
#   "エラー": "読めない・形式が不正・空の場合 ValueError"
# }
def _read_jsonl(path: Path) -> list[dict[str, Any]]:
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
        rows = [json.loads(line) for line in lines if line.strip()]
    except (OSError, ValueError) as error:
        raise ValueError(f"読めません: {path} ({error})") from error
    if not rows or not all(isinstance(row, dict) for row in rows):
        raise ValueError(f"1 行以上の JSON オブジェクトが必要です: {path}")
    return rows


# {
#   "責務": "値が有限の数であることを確認して返す",
#   "処理": ["bool・非数値・NaN・無限大を拒否する"],
#   "引数": {"value": "検査する値", "where": "エラー文に出す場所"},
#   "戻り値": "float",
#   "エラー": "有限の数でなければ ValueError"
# }
def _number(value: Any, where: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"{where} が有限の数ではありません: {value!r}")
    return float(value)


# {
#   "責務": "解析記録を (game, ply) で引ける形にする",
#   "処理": ["game と ply が整数で重複しないか確認する", "必須の数値項目を検査する", "ラベル項目の型と範囲を検査する"],
#   "引数": {"path": "analysis.jsonl"},
#   "戻り値": "{(game, ply): 行} の dict",
#   "エラー": "形式が不正な場合 ValueError"
# }
def _load_analysis(path: Path) -> dict[tuple[int, int], dict[str, Any]]:
    records: dict[tuple[int, int], dict[str, Any]] = {}
    for row in _read_jsonl(path):
        key = (row.get("game"), row.get("ply"))
        if any(isinstance(v, bool) or not isinstance(v, int) for v in key):
            raise ValueError(f"解析記録の game と ply は整数である必要があります: {key} ({path})")
        if key in records:
            raise ValueError(f"解析記録が重複しています: {key} ({path})")
        for field in ANALYSIS_FIELDS:
            _number(row.get(field), f"{path} {key} {field}")
        if "predicted_badness" in row and not 0 <= _number(row["predicted_badness"], f"{path} {key}") <= 1:
            raise ValueError(f"predicted_badness は 0 から 1 である必要があります: {key} ({path})")
        for field in ("forced_loss", "over_defense"):
            if field in row and not isinstance(row[field], bool):
                raise ValueError(f"{field} は真偽値である必要があります: {key} ({path})")
        records[key] = row
    return records


# {
#   "責務": "1 局の games.jsonl の行を検査し、評価対象の結果と手番の手の番号を返す",
#   "処理": ["result を a 視点の win/loss/draw にする", "開始手を除いた a の手番の ply を選ぶ（奇数手が先手）"],
#   "引数": {"row": "games.jsonl の 1 行", "path": "エラー文に出すファイル"},
#   "戻り値": "(game 番号, 結果, plies, a の ply の list) のタプル",
#   "エラー": "項目が不足・不正な場合 ValueError"
# }
def _parse_game(row: dict[str, Any], path: Path) -> tuple[int, str, int, list[int]]:
    result = {"a_win": "win", "b_win": "loss", "draw": "draw"}.get(row.get("result"))
    game, plies, a_is_black = row.get("game"), row.get("plies"), row.get("a_is_black")
    opening = row.get("opening_moves", [])
    valid_ints = all(isinstance(v, int) and not isinstance(v, bool) for v in (game, plies))
    if result is None or not valid_ints or plies < 0 or not isinstance(a_is_black, bool) or not isinstance(opening, list):
        raise ValueError(f"games.jsonl の項目が不正です: {path} game={game!r}")
    parity = 1 if a_is_black else 0
    own = [ply for ply in range(len(opening) + 1, plies + 1) if ply % 2 == parity]
    return game, result, plies, own


# {
#   "責務": "1 つの相手層のフォルダから、評価対象の指標 dict を求める",
#   "処理": ["局と解析記録を照合する", "katai_metrics で敗率・重大悪手率などを求める",
#           "玉の崩壊・駒損・評価の崩壊・劣勢からの即崩壊・勝ち切り率・下位分位点を求める",
#           "ラベルがある場合だけ false negative・強制負け・過剰防御の指標を加える",
#           "対局結果から Elo 差を求め、move_times があれば推論時間を加える"],
#   "引数": {
#     "folder": "games.jsonl と analysis.jsonl があるフォルダ",
#     "thresholds": "Profile の thresholds（major_cp, catastrophic_cp）",
#     "material_loss_threshold": "駒損の悪手とみなす下限（material-cmd の単位）",
#     "king_safety_threshold": "玉の安全度の崩壊とみなす低下量の下限（cp）"
#   },
#   "戻り値": "指標 dict。ラベルが無い指標は含めない。分母が 0 の survival_length と safe_conversion_rate は None",
#   "エラー": "不足・重複・ラベルの部分欠落・形式不正の場合 ValueError",
#   "補足": ["評価値は指した側から見た cp", "Elo 差は (得点+0.5)/(局数+1) から求め、全勝全敗でも有限にする"]
# }
def match_metrics(
    folder: Path, thresholds: dict[str, int], material_loss_threshold: float, king_safety_threshold: float
) -> dict[str, Any]:
    games_path = folder / GAMES_FILE_NAME
    records = _load_analysis(folder / ANALYSIS_FILE_NAME)
    major_cp, catastrophic_cp = thresholds["major_cp"], thresholds["catastrophic_cp"]

    games: list[dict[str, Any]] = []
    moves: list[dict[str, Any]] = []
    per_game: list[tuple[str, list[dict[str, Any]]]] = []
    times: list[float] = []
    seen: set[int] = set()
    for row in _read_jsonl(games_path):
        number, result, plies, own = _parse_game(row, games_path)
        if number in seen:
            raise ValueError(f"局番号が重複しています: {number} ({games_path})")
        seen.add(number)
        missing = [ply for ply in own if (number, ply) not in records]
        if missing:
            raise ValueError(f"解析記録に手がありません: game={number} ply={missing[:5]} ({folder})")
        own_rows = [records[(number, ply)] for ply in own]
        drops = [round(r["eval_before_cp"] - r["eval_after_cp"]) for r in own_rows]
        games.append({"result": result, "plies": plies, "eval_drops": drops})
        per_game.append((result, own_rows))
        moves.extend(own_rows)
        color = "black" if row["a_is_black"] else "white"
        for entry in row.get("move_times", []):
            if entry.get("color") == color:
                times.append(_number(entry.get("elapsed_ms"), f"{games_path} elapsed_ms"))

    metrics = kp.katai_metrics(games, major_cp, catastrophic_cp)
    n_games = len(games)

    collapsed = king = disadvantaged = immediate = chances = converted = 0
    minimums: list[float] = []
    for result, own_rows in per_game:
        # a の手の前後を順に並べる。相手の手で崩れた場合も検出できる
        evals = [v for r in own_rows for v in (r["eval_before_cp"], r["eval_after_cp"])]
        collapsed += any(x > -catastrophic_cp >= y for x, y in zip(evals, evals[1:]))
        king += any(r["king_safety_drop_cp"] >= king_safety_threshold for r in own_rows)
        bad = [r for r in own_rows if -catastrophic_cp < r["eval_before_cp"] <= -major_cp]
        disadvantaged += bool(bad)
        immediate += any(r["eval_after_cp"] <= -catastrophic_cp for r in bad)
        # 勝機は「指す前の評価が catastrophic_cp 以上の局面があった対局」とする
        if any(r["eval_before_cp"] >= catastrophic_cp for r in own_rows):
            chances += 1
            converted += result == "win"
        if evals:
            minimums.append(min(evals))

    metrics["eval_collapse_rate"] = collapsed / n_games
    metrics["king_safety_collapse_rate"] = king / n_games
    metrics["disadvantage_collapse_rate"] = immediate / disadvantaged if disadvantaged else 0.0
    metrics["material_blunder_rate"] = (
        sum(1 for r in moves if r["material_loss"] >= material_loss_threshold) / len(moves) if moves else 0.0
    )
    metrics["safe_conversion_rate"] = converted / chances if chances else None
    metrics["winning_chance_games"] = chances
    minimums.sort()
    metrics["eval_lower_quantile_cp"] = (
        minimums[max(math.ceil(LOWER_QUANTILE * len(minimums)) - 1, 0)] if minimums else None
    )

    for field in LABEL_FIELDS:
        count = sum(1 for r in moves if field in r)
        if count and count != len(moves):
            raise ValueError(f"ラベル {field} が一部の手にしかありません（{count}/{len(moves)}）: {folder}")
        if not count:
            continue
        if field == "predicted_badness":
            catastrophic = [r for r in moves if r["eval_before_cp"] - r["eval_after_cp"] >= catastrophic_cp]
            misses = sum(1 for r in catastrophic if r[field] < SAFE_BADNESS_THRESHOLD)
            metrics["catastrophic_false_negative_rate"] = misses / len(catastrophic) if catastrophic else 0.0
        elif field == "forced_loss":
            metrics["forced_loss_entry_rate"] = sum(any(r[field] for r in own) for _, own in per_game) / n_games
        else:
            metrics["over_defense_rate"] = sum(r[field] for r in moves) / len(moves)

    score = metrics["win_rate"] * n_games + 0.5 * metrics["draw_rate"] * n_games
    expected = (score + 0.5) / (n_games + 1)
    metrics["elo"] = -400.0 * math.log10(1.0 / expected - 1.0)
    if times:
        times.sort()
        metrics["inference_ms_mean"] = sum(times) / len(times)
        metrics["inference_ms_p95"] = times[math.ceil(0.95 * len(times)) - 1]
    return metrics


# {
#   "責務": "相手層ごとの判定をまとめて総合判定を決める",
#   "処理": ["公式と候補の相手層が一致するか確認する", "層ごとに judge_candidate を呼ぶ",
#           "対局数不足の層があれば needs_more_games",
#           "全層が安全規則と上限を満たし、どれかの層で改善があれば promote、それ以外は keep_champion"],
#   "引数": {"champion": "{相手名: 指標 dict}", "candidate": "{相手名: 指標 dict}", "profile": "検査済みの Profile"},
#   "戻り値": "{'decision': 総合判定, 'strata': {相手名: judge_candidate の結果}}",
#   "エラー": "相手層が空・不一致、または指標が足りない場合 ValueError"
# }
def judge_league(
    champion: dict[str, dict[str, Any]], candidate: dict[str, dict[str, Any]], profile: dict[str, Any]
) -> dict[str, Any]:
    if not champion or set(champion) != set(candidate):
        raise ValueError(f"相手層が一致しません: {sorted(champion)} / {sorted(candidate)}")
    strata = {name: kp.judge_candidate(champion[name], candidate[name], profile) for name in sorted(champion)}
    checks = [c for result in strata.values() for c in result["checks"]]
    if any(r["decision"] == "needs_more_games" for r in strata.values()):
        decision = "needs_more_games"
    elif all(c["passed"] for c in checks if c["name"].startswith(("safety:", "ceiling:"))) and any(
        c["passed"] for c in checks if c["name"].startswith("improve:")
    ):
        decision = "promote"
    else:
        decision = "keep_champion"
    return {"decision": decision, "strata": strata}


# {
#   "責務": "総合判定・層ごとの判定表・全指標の比較表を Markdown にする",
#   "処理": ["総合判定を書く", "層ごとに regression_report と全指標の比較表を書く"],
#   "引数": {"champion": "{相手名: 指標}", "candidate": "{相手名: 指標}", "profile": "Profile",
#           "benchmark_sha256": "局面集合の SHA-256"},
#   "戻り値": "(総合判定, Markdown の str)",
#   "エラー": "judge_league の ValueError を伝播する"
# }
def league_report(
    champion: dict[str, dict[str, Any]],
    candidate: dict[str, dict[str, Any]],
    profile: dict[str, Any],
    benchmark_sha256: str,
) -> tuple[str, str]:
    decision = judge_league(champion, candidate, profile)["decision"]
    lines = [f"# 総合判定: {decision}", ""]
    for name in sorted(champion):
        lines += [f"# 相手: {name}", "", kp.regression_report(champion[name], candidate[name], profile, benchmark_sha256)]
        lines += ["| 指標 | 公式 | 候補 |", "| --- | --- | --- |"]
        for metric in sorted(set(champion[name]) | set(candidate[name])):
            cells = []
            for side in (champion[name], candidate[name]):
                value = side.get(metric)
                cells.append("-" if value is None else f"{value:.4f}")
            lines.append(f"| {metric} | {cells[0]} | {cells[1]} |")
        lines.append("")
    return decision, "\n".join(lines)


# {
#   "責務": "「相手名=フォルダ」の引数の並びを dict にする",
#   "処理": ["区切りと重複を検査する"],
#   "引数": {"items": "文字列の list"},
#   "戻り値": "{相手名: Path}",
#   "エラー": "形式が不正または重複の場合 ValueError"
# }
def _parse_strata(items: list[str]) -> dict[str, Path]:
    strata: dict[str, Path] = {}
    for item in items:
        name, sep, folder = item.partition("=")
        if not name or not sep or not folder or name in strata:
            raise ValueError(f"「相手名=フォルダ」を重複なく指定してください: {item!r}")
        strata[name] = Path(folder)
    return strata


# {
#   "責務": "CLI を実行し、レポートを標準出力へ出して判定に応じた終了コードを返す",
#   "処理": ["Profile と局面集合を検査する", "benchmark_set_id の一致を確認する", "層ごとの指標を求める",
#           "league の rating を指定した場合は Elo を置き換える", "レポートを出力する"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": "終了コード（promote=0、keep_champion=1、needs_more_games・入力不備=2）",
#   "エラー": "入力の不備は標準エラーへ出して 2"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="usi_match の結果から かたいやつ の昇格を判定します。")
    parser.add_argument("--profile", required=True, type=Path)
    parser.add_argument("--benchmark", required=True, type=Path)
    parser.add_argument("--champion", required=True, action="append", metavar="相手名=フォルダ")
    parser.add_argument("--candidate", required=True, action="append", metavar="相手名=フォルダ")
    parser.add_argument("--material-loss-threshold", required=True, type=float)
    parser.add_argument("--king-safety-drop-threshold-cp", required=True, type=float)
    parser.add_argument("--champion-rating", type=float, help="league の rating（指定する時は両方）")
    parser.add_argument("--candidate-rating", type=float, help="league の rating（指定する時は両方）")
    args = parser.parse_args(argv)
    try:
        if (args.champion_rating is None) != (args.candidate_rating is None):
            raise ValueError("--champion-rating と --candidate-rating は両方指定してください")
        limits = [
            _number(args.material_loss_threshold, "--material-loss-threshold"),
            _number(args.king_safety_drop_threshold_cp, "--king-safety-drop-threshold-cp"),
        ]
        profile = kp.load_profile(json.loads(args.profile.read_text(encoding="utf-8")))
        benchmark, digest = kp.load_benchmark_set(json.loads(args.benchmark.read_text(encoding="utf-8")))
        if benchmark["set_id"] != profile["benchmark_set_id"]:
            raise ValueError("Profile の benchmark_set_id と局面集合の set_id が一致しません")
        sides = []
        for items, rating in ((args.champion, args.champion_rating), (args.candidate, args.candidate_rating)):
            side = {
                name: match_metrics(folder, profile["thresholds"], *limits)
                for name, folder in _parse_strata(items).items()
            }
            if rating is not None:
                for metrics in side.values():
                    metrics["elo"] = _number(rating, "rating")
            sides.append(side)
        decision, report = league_report(sides[0], sides[1], profile, digest)
    except (OSError, ValueError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 2
    print(report)
    return EXIT_CODES[decision]


if __name__ == "__main__":
    sys.exit(main())
