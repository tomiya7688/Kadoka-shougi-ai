#!/usr/bin/env python3
"""かたいやつの league evaluation 接続（Issue #201、標準ライブラリのみ）。

tools/usi_match の出力（summary.json と games.jsonl）、手ごとのラベル、AIリーグの Rating Store を読み、
katai_profile の昇格判定と regression report へつなぐ。評価対象の AI は usi_match の a 側とする。

手ごとのラベルを作る側（#15 BadMoveEvaluator、#200 Full Engine）は未接続で、この JSON 形式が接続口。

使い方:
  python3 league_eval.py --profile P.json --benchmark B.json --win-chance-cp N \\
    --champion 相手層=対局フォルダ=ラベル.json --candidate 相手層=対局フォルダ=ラベル.json \\
    [--rating-store ratings.txt --champion-id ID --candidate-id ID]

終了コード: promote=0、keep_champion=1、needs_more_games または入力の不備=2。
"""

# {
#   "責務": "対局結果・ラベル・rating から指標を作り、Champion/Candidate の判定へ接続する（モジュール全体）",
#   "処理": ["対局フォルダとラベルを突き合わせる", "指標を全体と相手層別に求める", "同一条件の局を対にして敗率差の区間を求める",
#           "判定と regression report を出力する"],
#   "引数": "なし（CLI または公開関数に渡す）",
#   "戻り値": "なし",
#   "エラー": "不正な入力は ValueError または adoption_gate.GateError",
#   "補足": ["対局の実行とラベルの生成は対象外"]
# }
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any

import katai_profile as kp

# 対局フォルダの読み込みと整合検査は既存の採用ゲートを使う
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "league_learning"))
import adoption_gate  # noqa: E402

LABELS_FORMAT = "kadoka.katai_move_labels"
RATING_HEADER = "kadoka.rating_store.v1"
# 手ごとのラベルのうち、真偽値で必須のもの
BOOL_LABELS = (
    "predicted_catastrophic",
    "eval_collapse",
    "king_safety_collapse",
    "material_blunder",
    "forced_loss_entry",
    "over_defense",
)
# 対局結果の変換（評価対象は a 側）
RESULTS = {"a_win": "win", "b_win": "loss", "draw": "draw"}


# {
#   "責務": "ラベル文書を検査し、局番号から局ラベルを引ける形にする",
#   "処理": ["形式名・版・evaluator_id を確認する", "局番号の重複を拒否する", "手ごとの整数と真偽値を検査する"],
#   "引数": {"doc": "ラベル文書の dict"},
#   "戻り値": "(evaluator_id, {局番号: 局ラベル}) のタプル",
#   "エラー": "形式や値が不正な場合 ValueError",
#   "補足": ["think_ms と peak_memory_mb は任意。無い場合は集計値を None にする"]
# }
def load_labels(doc: Any) -> tuple[str, dict[int, dict[str, Any]]]:
    if not isinstance(doc, dict) or doc.get("format") != LABELS_FORMAT or doc.get("version") != 1:
        raise ValueError("ラベル文書の形式または版が不正です")
    evaluator = doc.get("evaluator_id")
    if not isinstance(evaluator, str) or not evaluator or not isinstance(doc.get("games"), list):
        raise ValueError("ラベル文書には evaluator_id と games が必要です")
    by_game: dict[int, dict[str, Any]] = {}
    for entry in doc["games"]:
        if not isinstance(entry, dict) or not _is_int(entry.get("game")) or not isinstance(entry.get("moves"), list):
            raise ValueError("ラベルの各局には整数の game と moves が必要です")
        if entry["game"] in by_game:
            raise ValueError(f"ラベルの局番号が重複しています: {entry['game']}")
        _check_optional_amount(entry, "peak_memory_mb")
        for move in entry["moves"]:
            if not isinstance(move, dict) or not all(_is_int(move.get(k)) for k in ("eval_cp", "eval_drop_cp")):
                raise ValueError(f"局 {entry['game']}: eval_cp と eval_drop_cp は整数が必要です")
            if not all(isinstance(move.get(k), bool) for k in BOOL_LABELS):
                raise ValueError(f"局 {entry['game']}: 真偽値ラベルが不足しています: {BOOL_LABELS}")
            _check_optional_amount(move, "think_ms")
        by_game[entry["game"]] = entry
    return evaluator, by_game


# {
#   "責務": "bool を除く整数かを調べる",
#   "処理": ["型を確認する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": "整数なら True"
# }
def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": "任意項目の量（時間・メモリ）が 0 以上の有限数かを検査する",
#   "処理": ["キーが無ければ何もしない", "型と範囲を確認する"],
#   "引数": {"obj": "検査する dict", "key": "項目名"},
#   "戻り値": "なし",
#   "エラー": "不正な値は ValueError"
# }
def _check_optional_amount(obj: dict[str, Any], key: str) -> None:
    if key in obj:
        value = obj[key]
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
            raise ValueError(f"{key} は 0 以上の有限数である必要があります: {value!r}")


# {
#   "責務": "対局行とラベルを局ごとに突き合わせ、指標計算用の記録にする",
#   "処理": ["局の集合が一致するか確認する", "評価対象の手数（開始局面を除く a の手番）とラベル数が一致するか確認する",
#           "結果を win / loss / draw に変換する"],
#   "引数": {"rows": "games.jsonl の行", "labels": "load_labels の局ラベル", "tier": "相手層の名前"},
#   "戻り値": "局ごとの記録の list",
#   "エラー": "不一致や項目の欠落は ValueError",
#   "補足": ["先手の手は通算の偶数番目（0 始まり）"]
# }
def join_games(rows: list[dict[str, Any]], labels: dict[int, dict[str, Any]], tier: str) -> list[dict[str, Any]]:
    records = []
    numbers: set[int] = set()
    for row in rows:
        number, moves, opening = row.get("game"), row.get("moves"), row.get("opening_moves")
        if not _is_int(number) or number in numbers:
            raise ValueError(f"games.jsonl の game が整数でないか重複しています: {number!r}")
        numbers.add(number)
        if not isinstance(moves, list) or not isinstance(opening, list) or not isinstance(row.get("a_is_black"), bool):
            raise ValueError(f"局 {number}: moves・opening_moves・a_is_black が必要です")
        if row["result"] not in RESULTS or number not in labels:
            raise ValueError(f"局 {number}: result が不正か、ラベルがありません")
        parity = 0 if row["a_is_black"] else 1
        own = sum(1 for i in range(len(opening), len(moves)) if i % 2 == parity)
        if len(labels[number]["moves"]) != own:
            raise ValueError(f"局 {number}: ラベル数 {len(labels[number]['moves'])} が評価対象の手数 {own} と不一致です")
        records.append(
            {
                "result": RESULTS[row["result"]],
                "plies": len(moves),
                "moves": labels[number]["moves"],
                "peak_memory_mb": labels[number].get("peak_memory_mb"),
                "key": (tier, tuple(opening), row["a_is_black"]),
            }
        )
    if set(labels) != numbers:
        raise ValueError("ラベルに games.jsonl に無い局があります")
    return records


# {
#   "責務": "局ごとの記録から Profile の全指標を求める",
#   "処理": ["防御 4 指標と勝率は katai_metrics で求める", "敗率・安全勝ち切り率・劣勢からの崩壊率を対局単位で求める",
#           "ラベル由来の安全指標を求める", "負けた対局の手数の下位 10% と最短を求める"],
#   "引数": {"records": "join_games の記録", "profile": "検査済み Profile", "win_chance_cp": "勝機・劣勢とみなす評価値の絶対値"},
#   "戻り値": "指標の dict（分母が 0 の条件付き指標は None）",
#   "エラー": "記録が空の場合 ValueError",
#   "補足": ["勝機は手を指す前の eval_cp が +win_chance_cp 以上になった対局。分母はその対局数",
#           "catastrophic の手が無ければ見逃しは起き得ないため false_negative は 0.0"]
# }
def league_metrics(records: list[dict[str, Any]], profile: dict[str, Any], win_chance_cp: int) -> dict[str, Any]:
    if not records:
        raise ValueError("対局がありません")
    limits = profile["thresholds"]
    games = [
        {"result": r["result"], "plies": r["plies"], "eval_drops": [m["eval_drop_cp"] for m in r["moves"]]}
        for r in records
    ]
    metrics = kp.katai_metrics(games, limits["major_cp"], limits["catastrophic_cp"])
    moves = [m for r in records for m in r["moves"]]
    n_games, n_moves = len(records), len(moves)

    metrics["loss_rate"] = sum(r["result"] == "loss" for r in records) / n_games
    chances = [r for r in records if any(m["eval_cp"] >= win_chance_cp for m in r["moves"])]
    metrics["win_conversion_rate"] = sum(r["result"] == "win" for r in chances) / len(chances) if chances else None

    # 劣勢になった手以降に catastrophic の手がある対局を、即崩壊として数える
    behind, collapsed = 0, 0
    for r in records:
        start = next((i for i, m in enumerate(r["moves"]) if m["eval_cp"] <= -win_chance_cp), None)
        if start is not None:
            behind += 1
            collapsed += any(m["eval_drop_cp"] >= limits["catastrophic_cp"] for m in r["moves"][start:])
    metrics["disadvantaged_collapse_rate"] = collapsed / behind if behind else None

    actual = [m for m in moves if m["eval_drop_cp"] >= limits["catastrophic_cp"]]
    missed = sum(not m["predicted_catastrophic"] for m in actual)
    metrics["catastrophic_false_negative_rate"] = missed / len(actual) if actual else 0.0
    # 崩壊と強制負けは対局単位、駒損と過剰防御は手単位で数える
    for label, name in (
        ("eval_collapse", "eval_collapse_rate"),
        ("king_safety_collapse", "king_safety_collapse_rate"),
        ("forced_loss_entry", "forced_loss_entry_rate"),
    ):
        metrics[name] = sum(any(m[label] for m in r["moves"]) for r in records) / n_games
    for label, name in (("material_blunder", "material_blunder_rate"), ("over_defense", "over_defense_rate")):
        metrics[name] = sum(m[label] for m in moves) / n_moves if n_moves else 0.0

    losses = sorted(r["plies"] for r in records if r["result"] == "loss")
    # 下位分位は nearest-rank 法
    metrics["survival_p10"] = losses[math.ceil(len(losses) * 0.1) - 1] if losses else None
    metrics["survival_min"] = losses[0] if losses else None
    times = [m["think_ms"] for m in moves if "think_ms" in m]
    metrics["think_ms_mean"] = sum(times) / len(times) if times else None
    memory = [r["peak_memory_mb"] for r in records if r["peak_memory_mb"] is not None]
    metrics["peak_memory_mb"] = max(memory) if memory else None
    return metrics


# {
#   "責務": "Rating Store の本文から参加者の最新 rating を読む",
#   "処理": ["ヘッダーを確認する", "G 行を順に読み、対象が出た行の更新後 rating を残す"],
#   "引数": {"text": "kadoka.rating_store.v1 の本文", "participant_id": "参加者 ID"},
#   "戻り値": "最新の rating（float）",
#   "エラー": "形式が不正、または対象の対局が無い場合 ValueError",
#   "補足": ["更新値の再計算による検証は C++ の deserialize_rating_store が担当する"]
# }
def latest_rating(text: str, participant_id: str) -> float:
    lines = text.splitlines()
    if not lines or lines[0] != RATING_HEADER:
        raise ValueError("Rating Store の形式が不正です")
    rating = None
    for line in lines[1:]:
        fields = line.split("\t")
        if fields[0] != "G":
            continue
        if len(fields) != 9:
            raise ValueError("Rating Store の対局行の項目数が不正です")
        for id_index, rating_index in ((2, 5), (3, 7)):
            if fields[id_index] == participant_id:
                rating = float(fields[rating_index])
    if rating is None or not math.isfinite(rating):
        raise ValueError(f"rating がありません: {participant_id}")
    return rating


# {
#   "責務": "同一条件（相手層・開始局面・先後）の局を対にして、敗率差の 95% 区間を求める",
#   "処理": ["条件ごとに両者の局を順に対にする", "対ごとの敗北の差（候補 - 公式）の平均と正規近似の区間を求める"],
#   "引数": {"champion": "公式の記録", "candidate": "候補の記録"},
#   "戻り値": "pairs, mean, low, high の dict（対が 2 未満なら mean 以外または全てが None）",
#   "エラー": "なし",
#   "補足": ["区間は報告用で、判定の閾値にはしない（運用の閾値は実測後に決める #201）"]
# }
def paired_loss_difference(champion: list[dict[str, Any]], candidate: list[dict[str, Any]]) -> dict[str, Any]:
    pool: dict[tuple, list[int]] = {}
    for r in champion:
        pool.setdefault(r["key"], []).append(int(r["result"] == "loss"))
    diffs = []
    for r in candidate:
        if pool.get(r["key"]):
            diffs.append(int(r["result"] == "loss") - pool[r["key"]].pop(0))
    n = len(diffs)
    mean = sum(diffs) / n if n else None
    low = high = None
    if n >= 2:
        variance = sum((d - mean) ** 2 for d in diffs) / (n - 1)
        half = 1.96 * math.sqrt(variance / n)
        low, high = mean - half, mean + half
    return {"pairs": n, "mean": mean, "low": low, "high": high}


# {
#   "責務": "全体と相手層別の判定をまとめて、最終判定と regression report を作る",
#   "処理": ["相手層の集合が両者で一致するか確認する", "全体を judge_candidate で判定する",
#           "相手層ごとに安全規則と上限を確認し、1 つでも不合格なら promote を keep_champion にする",
#           "敗率差の区間と指標の表を報告に加える"],
#   "引数": {"champion": "相手層ごとの公式の記録", "candidate": "相手層ごとの候補の記録", "profile": "検査済み Profile",
#           "benchmark_sha256": "固定局面集合の SHA-256", "win_chance_cp": "勝機の評価値",
#           "ratings": "(公式, 候補) の rating。無ければ None"},
#   "戻り値": "(判定文字列, Markdown の str) のタプル",
#   "エラー": "相手層の不一致や必要な指標の欠落は ValueError",
#   "補足": ["min_games は全体の対局数に適用する。相手層別の改善指標は判定に使わない"]
# }
def evaluate_league(
    champion: dict[str, list[dict[str, Any]]],
    candidate: dict[str, list[dict[str, Any]]],
    profile: dict[str, Any],
    benchmark_sha256: str,
    win_chance_cp: int,
    ratings: tuple[float, float] | None = None,
) -> tuple[str, str]:
    if set(champion) != set(candidate) or not champion:
        raise ValueError("公式と候補の相手層が一致しません")
    all_champ = [r for tier in sorted(champion) for r in champion[tier]]
    all_cand = [r for tier in sorted(candidate) for r in candidate[tier]]
    totals = [league_metrics(x, profile, win_chance_cp) for x in (all_champ, all_cand)]
    if ratings is not None:
        totals[0]["elo"], totals[1]["elo"] = ratings
    decision = kp.judge_candidate(totals[0], totals[1], profile)["decision"]
    report = kp.regression_report(totals[0], totals[1], profile, benchmark_sha256)

    tier_lines = ["### 相手層別の安全判定", ""]
    for tier in sorted(champion):
        pair = [league_metrics(x[tier], profile, win_chance_cp) for x in (champion, candidate)]
        failed = [r["metric"] for r in profile["safety_rules"]
                  if kp._metric_value(pair[1], r["metric"]) - kp._metric_value(pair[0], r["metric"]) > r["max_worsening"]]
        failed += [n for n, limit in profile["ceilings"].items() if kp._metric_value(pair[1], n) > limit]
        tier_lines.append(f"- {tier}: {'不合格 ' + ', '.join(failed) if failed else '合格'}")
        if failed and decision == "promote":
            decision = "keep_champion"

    ci = paired_loss_difference(all_champ, all_cand)
    text = lambda v: "-" if v is None else f"{v:.4f}"
    lines = tier_lines + [
        "",
        f"同一条件の対: {ci['pairs']} / 敗率差（候補 - 公式）: {text(ci['mean'])} "
        f"95%区間 [{text(ci['low'])}, {text(ci['high'])}]",
        "",
        "| 指標 | 公式 | 候補 |",
        "| --- | --- | --- |",
    ]
    lines += [f"| {name} | {text(totals[0][name])} | {text(totals[1][name])} |" for name in sorted(totals[0])]
    lines += ["", f"最終判定: **{decision}**", ""]
    return decision, report + "\n" + "\n".join(lines)


# {
#   "責務": "「相手層=対局フォルダ=ラベル」の指定を読み、相手層ごとの記録にする",
#   "処理": ["指定を分割する", "adoption_gate で summary と games.jsonl の整合を検査する", "ラベルと突き合わせる",
#           "evaluator_id を集める"],
#   "引数": {"specs": "指定の list", "evaluators": "evaluator_id を追加する set"},
#   "戻り値": "{相手層: 記録} の dict",
#   "エラー": "指定や入力の不備は ValueError または GateError"
# }
def _load_side(specs: list[str], evaluators: set[str]) -> dict[str, list[dict[str, Any]]]:
    tiers: dict[str, list[dict[str, Any]]] = {}
    for spec in specs:
        parts = spec.split("=")
        if len(parts) != 3 or not all(parts) or parts[0] in tiers:
            raise ValueError(f"指定は一意な 相手層=対局フォルダ=ラベル です: {spec!r}")
        tier, folder, label_path = parts[0], Path(parts[1]), Path(parts[2])
        adoption_gate.load_side(folder / "summary.json")
        evaluator, labels = load_labels(json.loads(label_path.read_text(encoding="utf-8")))
        evaluators.add(evaluator)
        tiers[tier] = join_games(adoption_gate.load_games(folder), labels, tier)
    return tiers


# {
#   "責務": "CLI を実行し、regression report を出力して終了コードを返す",
#   "処理": ["引数を解析する", "Profile と局面集合を検査する", "両者の記録と rating を読む",
#           "判定元（evaluator_id）が 1 つであることを確認する", "報告を出力する"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": "promote=0、keep_champion=1、needs_more_games と入力の不備=2"
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="かたいやつの league evaluation で昇格を判定します。")
    parser.add_argument("--profile", required=True, type=Path)
    parser.add_argument("--benchmark", required=True, type=Path)
    parser.add_argument("--win-chance-cp", required=True, type=int)
    parser.add_argument("--champion", required=True, action="append", metavar="層=フォルダ=ラベル")
    parser.add_argument("--candidate", required=True, action="append", metavar="層=フォルダ=ラベル")
    parser.add_argument("--rating-store", type=Path)
    parser.add_argument("--champion-id")
    parser.add_argument("--candidate-id")
    args = parser.parse_args(argv)
    rating_args = (args.rating_store, args.champion_id, args.candidate_id)
    if any(a is not None for a in rating_args) and not all(a is not None for a in rating_args):
        parser.error("--rating-store・--champion-id・--candidate-id は一緒に指定してください")
    if args.win_chance_cp < 1:
        parser.error("--win-chance-cp は 1 以上で指定してください")
    try:
        profile = kp.load_profile(json.loads(args.profile.read_text(encoding="utf-8")))
        benchmark, digest = kp.load_benchmark_set(json.loads(args.benchmark.read_text(encoding="utf-8")))
        if benchmark["set_id"] != profile["benchmark_set_id"]:
            raise ValueError("Profile の benchmark_set_id と局面集合の set_id が一致しません")
        evaluators: set[str] = set()
        champion = _load_side(args.champion, evaluators)
        candidate = _load_side(args.candidate, evaluators)
        if len(evaluators) != 1:
            raise ValueError(f"ラベルの判定元は 1 つである必要があります: {sorted(evaluators)}")
        ratings = None
        if args.rating_store is not None:
            text = args.rating_store.read_text(encoding="utf-8")
            ratings = (latest_rating(text, args.champion_id), latest_rating(text, args.candidate_id))
        decision, report = evaluate_league(champion, candidate, profile, digest, args.win_chance_cp, ratings)
    except (OSError, ValueError, adoption_gate.GateError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 2
    print(report)
    return {"promote": 0, "keep_champion": 1}.get(decision, 2)


if __name__ == "__main__":
    sys.exit(main())
