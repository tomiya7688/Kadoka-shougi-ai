#!/usr/bin/env python3
"""固定条件の対局結果から、候補 AI ごとの相手層別 matchup matrix と最悪相手層の勝率を求める純粋ロジック。対局や学習は起動しない。"""

from __future__ import annotations

from fractions import Fraction

from population_gate import PopulationGateError, population_rate

# 対局集計 1 件が持つべき項目名。固定条件（予算・seed・版など）は condition に入れる。
_REQUIRED_ENTRY_KEYS = ("candidate", "population", "games", "a_win", "condition")


# {
#   "責務": {"_is_int": "値が bool を除く整数かを判定する"},
#   "処理": ["bool を除外してから int か検査する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"is_int": "bool を除く整数なら True"},
#   "補足": ["population_gate の同名関数と同じ規則。bool は int の下位型なので先に除外する"]
# }
def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"_check_entry": "1 件の対局集計の形と値を検査する"},
#   "処理": ["必須の項目があるか検査する", "candidate と population が空でない文字列か検査する", "condition が空でない、文字列の key と value の辞書か検査する", "games と a_win は population_rate で検査する"],
#   "引数": {"entry": "candidate・population・games・a_win・condition を持つ辞書"},
#   "戻り値": {"rate": "勝率（Fraction）"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "項目が無い、型が不正、または統計が範囲外のとき"}
# }
def _check_entry(entry: dict) -> Fraction:
    if not isinstance(entry, dict) or any(key not in entry for key in _REQUIRED_ENTRY_KEYS):
        raise PopulationGateError("対局集計は candidate・population・games・a_win・condition を持つ辞書で指定してください")
    for key in ("candidate", "population"):
        if not isinstance(entry[key], str) or not entry[key]:
            raise PopulationGateError(f"{key} は空でない文字列で指定してください")
    condition = entry["condition"]
    if not isinstance(condition, dict) or not condition:
        raise PopulationGateError("condition は 1 件以上の項目を持つ辞書で指定してください")
    for key, value in condition.items():
        if not isinstance(key, str) or not key or not isinstance(value, str) or not value:
            raise PopulationGateError("condition の key と value は空でない文字列で指定してください")
    return population_rate(entry)


# {
#   "責務": {"build_benchmark": "固定条件の対局集計から、候補ごとの相手層別 matchup matrix と最悪相手層の勝率（robustness）を作る"},
#   "処理": ["min_games と entries を検査する", "全件の condition が同じかを検査する（固定条件の確認）", "候補と相手層の組が重複しないか検査する", "候補ごとに相手層の勝率を matrix に入れる", "候補ごとに、局数が min_games 以上の相手層の中で最も低い勝率を求める", "判定できる相手層が無い候補は worst を None にし、局数不足の相手層を一覧に入れる"],
#   "引数": {"min_games": "最悪相手層の判定に必要な相手層ごとの最少局数（1 以上の整数）", "entries": "candidate・population・games・a_win・condition を持つ対局集計の一覧"},
#   "戻り値": {"result": "condition（固定条件の写し）、matrix（候補名から相手層名から統計と勝率への辞書）、robustness（候補名から worst_population・worst_rate・undetermined・missing の辞書）、min_games"},
#   "副作用": ["なし"],
#   "エラー": {"PopulationGateError": "min_games や entries が不正、固定条件が一致しない、組が重複する、または集計が不正なとき"},
#   "補足": ["最悪相手層の勝率は robustness の指標であり、厳密な exploitability とは呼ばない（#304）", "min_games の値は提案値であり、実測後に見直す（#304）", "同点の最悪相手層は名前順で先のものを選び、入力の順序に依存しない"]
# }
def build_benchmark(min_games: int, entries: list[dict]) -> dict:
    if not _is_int(min_games) or min_games < 1:
        raise PopulationGateError("min_games は 1 以上の整数で指定してください")
    if not isinstance(entries, list) or not entries:
        raise PopulationGateError("entries は 1 件以上の一覧で指定してください")

    condition = entries[0].get("condition") if isinstance(entries[0], dict) else None
    matrix: dict[str, dict[str, dict]] = {}
    for entry in entries:
        rate = _check_entry(entry)
        if entry["condition"] != condition:
            # 予算・seed・版が違う結果を同じ表に並べると、比較の前提が崩れるため拒否する。
            raise PopulationGateError("全件の固定条件（condition）は一致している必要があります")
        row = matrix.setdefault(entry["candidate"], {})
        if entry["population"] in row:
            raise PopulationGateError(f"候補 {entry['candidate']} と相手層 {entry['population']} の組が重複しています")
        row[entry["population"]] = {"games": entry["games"], "a_win": entry["a_win"], "rate": rate}

    populations = sorted({name for row in matrix.values() for name in row})
    robustness: dict[str, dict] = {}
    for candidate in sorted(matrix):
        row = matrix[candidate]
        determined = [name for name in sorted(row) if row[name]["games"] >= min_games]
        undetermined = [name for name in sorted(row) if row[name]["games"] < min_games]
        worst_population = None
        worst_rate = None
        # 名前順に見て、同じ勝率なら先の名前を選ぶ（入力の順序に依存しない）。
        for name in determined:
            rate = row[name]["rate"]
            if worst_rate is None or rate < worst_rate:
                worst_population = name
                worst_rate = rate
        robustness[candidate] = {
            "worst_population": worst_population,
            "worst_rate": worst_rate,
            "undetermined": undetermined,
            "missing": [name for name in populations if name not in row],
        }
    return {
        "condition": dict(condition),
        "matrix": {candidate: {name: matrix[candidate][name] for name in sorted(matrix[candidate])} for candidate in sorted(matrix)},
        "robustness": robustness,
        "min_games": min_games,
    }
