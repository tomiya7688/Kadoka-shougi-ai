#!/usr/bin/env python3
"""かたいやつ昇格判定の入力づくりと CLI（標準ライブラリのみ）。

局面の評価記録と固定ベンチマーク局面集合からラベル由来の指標を求め、league の対局記録を
指標の入力へ変換し、Champion/Candidate の判定と regression report を実行する。

使い方:
  python3 katai_gate.py --profile P.json --benchmark B.json --champion C.json --candidate D.json

終了コードは 0: promote、1: keep_champion、2: 対局数不足または入力不備。
"""

# {
#   "責務": "昇格判定の入力づくり（局面指標・league 対局）と CLI を提供する（モジュール全体）",
#   "処理": ["局面の評価記録からラベル指標を求める", "固定局面集合の全局面の結果を集計する",
#           "league の対局記録を対局記録形式へ変換する", "指標ファイルから判定と report を出力する"],
#   "引数": "なし（公開関数または CLI 引数で受け取る）",
#   "戻り値": "なし（モジュールまたは CLI として使う）",
#   "エラー": "不正な入力は ValueError（CLI は終了コード2）",
#   "補足": ["評価値は #198 の学習 Evaluator、局面の実行は #200 の Engine が出す。本モジュールは受け口だけを持ち接続しない"]
# }
from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
import katai_profile as kp  # noqa: E402

# 局面の評価記録が持つキー（整数は手番側から見た cp、残りは真偽値）
POSITION_INT_KEYS = ("best_cp", "chosen_cp", "king_safety_drop_cp", "material_drop_cp")
POSITION_BOOL_KEYS = ("predicted_catastrophic", "forced_loss_before", "forced_loss_after", "chose_defensive_move")


# {
#   "責務": "局面の評価記録から、ラベル由来の安全指標・過剰防御率・最悪側の悪化量を求める",
#   "処理": ["全記録のキーと型を検査する", "悪化量を max(best_cp - chosen_cp, 0) とする",
#           "指標ごとの分母（対象局面）と真の件数を数える", "悪化量の上位10%点と最大値を求める"],
#   "引数": {
#     "records": "局面の評価記録の list（POSITION_INT_KEYS と POSITION_BOOL_KEYS を持つ）",
#     "thresholds": "Profile の thresholds（major_cp, catastrophic_cp, winning_cp）"
#   },
#   "戻り値": "n_positions、各指標の率、drop_p90_cp、worst_drop_cp を持つ dict。分母が0の率は None",
#   "エラー": "記録が空、キーの過不足、型の不一致の場合 ValueError",
#   "補足": ["偽陰性率の分母は実際に catastrophic だった手。該当が無ければ見逃しは無いので 0.0",
#           "eval collapse は負けでない局面から -catastrophic_cp 以下へ落ちた割合",
#           "劣勢即崩壊は best_cp が -major_cp 以下の局面で catastrophic な悪化をした割合",
#           "玉の崩壊と駒損は各悪化量が major_cp 以上", "過剰防御は勝機の局面で受けの手を選び major_cp 以上悪化した割合"]
# }
def position_metrics(records: list[dict[str, Any]], thresholds: dict[str, int]) -> dict[str, Any]:
    if not isinstance(records, list) or not records:
        raise ValueError("局面の評価記録は空でない list である必要があります")
    major = thresholds["major_cp"]
    catastrophic = thresholds["catastrophic_cp"]
    winning = thresholds["winning_cp"]
    for record in records:
        kp._check_exact_keys(record, POSITION_INT_KEYS + POSITION_BOOL_KEYS, "局面の評価記録")
        if any(type(record[key]) is not int for key in POSITION_INT_KEYS):
            raise ValueError(f"cp の値は整数である必要があります: {record!r}")
        if any(type(record[key]) is not bool for key in POSITION_BOOL_KEYS):
            raise ValueError(f"フラグは bool である必要があります: {record!r}")

    drops = [max(r["best_cp"] - r["chosen_cp"], 0) for r in records]
    pairs = list(zip(records, drops))

    # {
    #   "責務": "対象局面のうち条件を満たす割合を求める",
    #   "処理": ["対象を絞り、条件を満たす件数を対象数で割る"],
    #   "引数": {"target": "対象かを返す関数", "hit": "該当かを返す関数"},
    #   "戻り値": "割合。対象が0件なら None"
    # }
    def rate(target: Any, hit: Any) -> float | None:
        selected = [(r, d) for r, d in pairs if target(r, d)]
        return sum(1 for r, d in selected if hit(r, d)) / len(selected) if selected else None

    false_negative = rate(lambda r, d: d >= catastrophic, lambda r, d: not r["predicted_catastrophic"])
    ordered = sorted(drops)
    return {
        "n_positions": len(records),
        "catastrophic_false_negative_rate": 0.0 if false_negative is None else false_negative,
        "eval_collapse_rate": rate(
            lambda r, d: r["best_cp"] > -catastrophic, lambda r, d: r["chosen_cp"] <= -catastrophic
        ),
        "losing_collapse_rate": rate(lambda r, d: r["best_cp"] <= -major, lambda r, d: d >= catastrophic),
        "king_safety_collapse_rate": rate(lambda r, d: True, lambda r, d: r["king_safety_drop_cp"] >= major),
        "material_blunder_rate": rate(lambda r, d: True, lambda r, d: r["material_drop_cp"] >= major),
        "forced_loss_entry_rate": rate(
            lambda r, d: not r["forced_loss_before"], lambda r, d: r["forced_loss_after"]
        ),
        "over_defense_rate": rate(
            lambda r, d: r["best_cp"] >= winning, lambda r, d: r["chose_defensive_move"] and d >= major
        ),
        "drop_p90_cp": ordered[math.ceil(len(ordered) * 9 / 10) - 1],
        "worst_drop_cp": ordered[-1],
    }


# {
#   "責務": "固定ベンチマーク局面集合の全局面の評価記録から指標を求め、集合の SHA-256 を付ける",
#   "処理": ["集合を検査し、Profile の benchmark_set_id と一致するか確認する",
#           "結果の局面 id が集合と過不足なく一致するか確認する", "position_metrics で集計する"],
#   "引数": {"benchmark": "局面集合の dict", "results": "局面 id から評価記録への dict", "profile": "検査済みの Profile"},
#   "戻り値": "position_metrics の結果に benchmark_sha256 を加えた dict",
#   "エラー": "集合 id の不一致、局面の欠落や余分、記録の不正の場合 ValueError",
#   "補足": ["一部の局面だけを実行した結果は、都合のよい局面の選別を防ぐため拒否する"]
# }
def benchmark_metrics(benchmark: Any, results: dict[str, Any], profile: dict[str, Any]) -> dict[str, Any]:
    normalized, digest = kp.load_benchmark_set(benchmark)
    if normalized["set_id"] != profile["benchmark_set_id"]:
        raise ValueError(f"Profile の局面集合と異なります: {normalized['set_id']!r}")
    ids = [p["id"] for p in normalized["positions"]]
    kp._check_exact_keys(results, tuple(ids), "局面の結果")
    metrics = position_metrics([results[i] for i in ids], profile["thresholds"])
    metrics["benchmark_sha256"] = digest
    return metrics


# {
#   "責務": "AIリーグの MatchRecord（JSON Lines）を、参加者視点の対局記録へ変換する",
#   "処理": ["行ごとに JSON を読む", "参加者が関わらない対局と未完了の対局を除く",
#           "勝敗を参加者視点へ変える", "record_reference に対応する詳細（手数・悪化量など）を足す"],
#   "引数": {
#     "match_lines": "match_result_store の保存内容（JSON Lines 文字列）",
#     "participant_id": "評価する参加者の ID",
#     "details": "record_reference から {plies, eval_drops, 任意の evals 等} への dict"
#   },
#   "戻り値": "katai_metrics に渡せる対局記録の list",
#   "エラー": "JSON や結果の値が不正、match_id の重複、詳細の欠落の場合 ValueError",
#   "補足": ["plies は #200 の対局実行、eval_drops は #198 の Evaluator が出す値で、本関数は受け取るだけ",
#           "詳細の無い対局を黙って除かない（敗局だけが欠けると敗率が下がるため）"]
# }
def league_games(match_lines: str, participant_id: str, details: dict[str, Any]) -> list[dict[str, Any]]:
    games: list[dict[str, Any]] = []
    seen: set[str] = set()
    for line in match_lines.split("\n"):
        if not line:
            continue
        match = json.loads(line)
        try:
            match_id, sente, gote = match["match_id"], match["sente"], match["gote"]
            result, reference = match["result"], match["record_reference"]
        except (KeyError, TypeError) as exc:
            raise ValueError(f"MatchRecord の必須項目がありません: {line!r}") from exc
        if match_id in seen:
            raise ValueError(f"match_id が重複しています: {match_id!r}")
        seen.add(match_id)
        if result not in ("win_sente", "win_gote", "draw", "incomplete"):
            raise ValueError(f"未知の対局結果です: {result!r}")
        if participant_id not in (sente, gote) or result == "incomplete":
            continue
        if reference not in details:
            raise ValueError(f"対局の詳細がありません: {reference!r}")
        if result == "draw":
            own = "draw"
        else:
            own = "win" if (result == "win_sente") == (participant_id == sente) else "loss"
        games.append({**details[reference], "result": own})
    return games


# {
#   "責務": "指標ファイルを読み、昇格判定と regression report を出力する",
#   "処理": ["Profile と局面集合を検査する", "指標の benchmark_sha256 が局面集合と一致するか確認する",
#           "report を標準出力へ書き、判定を終了コードにする"],
#   "引数": {"argv": "CLI 引数。None なら sys.argv を使う"},
#   "戻り値": "0: promote、1: keep_champion、2: 対局数不足または入力不備",
#   "副作用": "ファイルを読み、標準出力と標準エラー出力へ書く",
#   "補足": ["終了コードは tools/league_learning/adoption_gate.py と同じ向き"]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="かたいやつの Champion/Candidate 昇格判定")
    for name in ("profile", "benchmark", "champion", "candidate"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        docs = {
            name: json.loads(getattr(args, name).read_text(encoding="utf-8"))
            for name in ("profile", "benchmark", "champion", "candidate")
        }
        profile = kp.load_profile(docs["profile"])
        benchmark, digest = kp.load_benchmark_set(docs["benchmark"])
        if benchmark["set_id"] != profile["benchmark_set_id"]:
            raise ValueError("Profile と局面集合の id が一致しません")
        for side in ("champion", "candidate"):
            if docs[side].get("benchmark_sha256") != digest:
                raise ValueError(f"{side} の benchmark_sha256 が局面集合と一致しません")
        decision = kp.judge_candidate(docs["champion"], docs["candidate"], profile)["decision"]
        print(kp.regression_report(docs["champion"], docs["candidate"], profile, digest))
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 2
    return {"promote": 0, "keep_champion": 1}.get(decision, 2)


if __name__ == "__main__":
    sys.exit(main())
