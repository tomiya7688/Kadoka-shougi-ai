#!/usr/bin/env python3
"""かたいやつ用の防御性能 Profile（標準ライブラリのみ）。

防御性能の評価 Profile、固定ベンチマーク局面集合の形式、Champion/Candidate の昇格判定、
regression report をまとめる。防御指標は tools/defense_metrics の集計を使い、勝率と手数の指標を足す。

使い方:
  from katai_profile import load_profile, load_benchmark_set, katai_metrics, judge_candidate, regression_report

1件の対局記録は defense_metrics と同じ形式: {"result": "win" | "loss" | "draw", "plies": 整数, "eval_drops": [整数cp, ...]}
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "かたいやつの Profile・ベンチマーク形式・昇格判定・regression report を提供する（モジュール全体）",
#   "処理": ["Profile の形式を検査する", "固定ベンチマーク局面集合の形式を検査する", "対局記録から指標を求める",
#           "Champion と Candidate を比べて promote か keep_champion かを決める", "判定結果を Markdown 表にする"],
#   "引数": "なし（公開関数に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["標準ライブラリのみを使う", "局面の合法手生成と対局の実行は対象外（依存: #200 Full Engine、#15 BadMoveEvaluator）"]
# }
from __future__ import annotations

import copy
import hashlib
import json
import math
import sys
from pathlib import Path
from typing import Any

# 防御指標の集計は既存の tools/defense_metrics を使う（同じ形式で二重実装しない）
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "defense_metrics"))
from defense_metrics import defense_metrics  # noqa: E402

PROFILE_FORMAT = "kadoka.katai_evaluation_profile"
BENCHMARK_FORMAT = "kadoka.katai_benchmark_set"
FORMAT_VERSION = 1

# 固定ベンチマーク局面集合に必ず含むカテゴリ（Issue #201 の 6 種類）
BENCHMARK_CATEGORIES = (
    "king_check_sequence",
    "defensive_single_move",
    "material_gain_king_danger",
    "tactical_refutation",
    "all_candidates_bad",
    "winning_but_risky",
)

# 値が小さいほど良い安全指標。対局記録だけで計算できるものは計算し、それ以外は入力で受け取る
SAFETY_METRICS = (
    "major_blunder_rate",
    "catastrophic_rate",
    "catastrophic_false_negative_rate",
    "eval_collapse_rate",
    "king_safety_collapse_rate",
    "material_blunder_rate",
    "forced_loss_entry_rate",
)
# 上限を超えてはいけない指標（過剰防御・千日手）
CEILING_METRICS = ("over_defense_rate", "draw_rate")
# 局面ラベルから label_rates で求める指標（対局記録だけでは計算できない）
LABEL_METRICS = (
    "catastrophic_false_negative_rate",
    "eval_collapse_rate",
    "king_safety_collapse_rate",
    "material_blunder_rate",
    "forced_loss_entry_rate",
    "over_defense_rate",
)
# 昇格の根拠にできる指標。勝率は単独では根拠にしない
IMPROVEMENT_METRICS = ("elo", "survival_length")
# league の rating store 文書の形式名と、参加者の初期 Rating（tools/ai_league の RatingStore と同じ値）
LEAGUE_RATING_FORMAT = "kadoka.rating_store.v1"
LEAGUE_INITIAL_RATING = 1500.0
# 安全規則に必ず含める指標（重大悪手の増加と catastrophic の増加を昇格させない）
REQUIRED_SAFETY_RULES = ("major_blunder_rate", "catastrophic_rate")

PROFILE_KEYS = (
    "format",
    "version",
    "profile_id",
    "benchmark_set_id",
    "thresholds",
    "min_games",
    "safety_rules",
    "ceilings",
    "improvement",
)


# {
#   "責務": "数値が有限の int または float であることを確認する（bool は数値として扱わない）",
#   "処理": ["bool を除外する", "int または float かを確認する", "NaN と無限大を除外する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": "有限の数値なら True、そうでなければ False",
#   "エラー": "なし",
#   "補足": ["評価値の単位 cp は整数で扱う"]
# }
def _is_finite_number(value: Any) -> bool:
    # bool は int の一種だが、数値の入力としては受け付けない
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return False
    return math.isfinite(value)


# {
#   "責務": "辞書のキーが期待する集合と一致することを確認する",
#   "処理": ["余分なキーを検出する", "足りないキーを検出する"],
#   "引数": {"obj": "検査する dict", "expected": "必要なキーの一覧", "name": "エラー文に使う名前"},
#   "戻り値": "なし（不一致の場合は例外を送出する）",
#   "エラー": "キーが不一致なら ValueError",
#   "補足": ["未知のキーを許すと版をまたぐ読み違いが起きるため、厳密に一致させる"]
# }
def _check_exact_keys(obj: Any, expected: tuple[str, ...], name: str) -> None:
    if not isinstance(obj, dict):
        raise ValueError(f"{name} は dict である必要があります: {type(obj).__name__}")
    extra = sorted(set(obj) - set(expected))
    missing = sorted(set(expected) - set(obj))
    if extra or missing:
        raise ValueError(f"{name} のキーが不一致です: 余分={extra} 不足={missing}")


# {
#   "責務": "Profile を検査し、正規化した複製を返す",
#   "処理": ["形式名と版を確認する", "閾値・min_games・上限・改善条件の型と範囲を確認する",
#           "安全規則に必須指標が含まれ、重複や未知の指標が無いことを確認する"],
#   "引数": {"doc": "Profile の dict"},
#   "戻り値": "検査済みの Profile の dict（複製）",
#   "エラー": "形式・版・値・指標名が不正な場合 ValueError",
#   "補足": ["閾値の具体値は本文で決めず、利用側が Profile に書く（#200 の「閾値は実測後に定義する」）"]
# }
def load_profile(doc: Any) -> dict[str, Any]:
    _check_exact_keys(doc, PROFILE_KEYS, "profile")
    if doc["format"] != PROFILE_FORMAT or doc["version"] != FORMAT_VERSION:
        raise ValueError(f"未知の形式または版です: {doc['format']!r} v{doc['version']!r}")
    if not isinstance(doc["profile_id"], str) or not doc["profile_id"]:
        raise ValueError("profile_id は空でない文字列である必要があります")
    if not isinstance(doc["benchmark_set_id"], str) or not doc["benchmark_set_id"]:
        raise ValueError("benchmark_set_id は空でない文字列である必要があります")

    thresholds = doc["thresholds"]
    _check_exact_keys(thresholds, ("major_cp", "catastrophic_cp"), "thresholds")
    for key in ("major_cp", "catastrophic_cp"):
        value = thresholds[key]
        if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
            raise ValueError(f"thresholds.{key} は 1 以上の整数である必要があります: {value!r}")
    if thresholds["catastrophic_cp"] < thresholds["major_cp"]:
        raise ValueError("catastrophic_cp は major_cp 以上である必要があります")

    min_games = doc["min_games"]
    if isinstance(min_games, bool) or not isinstance(min_games, int) or min_games < 1:
        raise ValueError(f"min_games は 1 以上の整数である必要があります: {min_games!r}")

    rules = doc["safety_rules"]
    if not isinstance(rules, list) or not rules:
        raise ValueError("safety_rules は空でない list である必要があります")
    seen: set[str] = set()
    for rule in rules:
        _check_exact_keys(rule, ("metric", "max_worsening"), "safety_rules の要素")
        if rule["metric"] not in SAFETY_METRICS:
            raise ValueError(f"未知の安全指標です: {rule['metric']!r}")
        if rule["metric"] in seen:
            raise ValueError(f"安全指標の規則が重複しています: {rule['metric']!r}")
        seen.add(rule["metric"])
        if not _is_finite_number(rule["max_worsening"]) or rule["max_worsening"] < 0:
            raise ValueError(f"max_worsening は 0 以上の有限数である必要があります: {rule['max_worsening']!r}")
    missing_required = [m for m in REQUIRED_SAFETY_RULES if m not in seen]
    if missing_required:
        raise ValueError(f"safety_rules に必須指標がありません: {missing_required}")

    ceilings = doc["ceilings"]
    _check_exact_keys(ceilings, CEILING_METRICS, "ceilings")
    for key in CEILING_METRICS:
        value = ceilings[key]
        if not _is_finite_number(value) or not 0 <= value <= 1:
            raise ValueError(f"ceilings.{key} は 0 から 1 の有限数である必要があります: {value!r}")

    improvement = doc["improvement"]
    _check_exact_keys(improvement, ("min_gains",), "improvement")
    gains = improvement["min_gains"]
    if not isinstance(gains, dict) or not gains:
        raise ValueError("improvement.min_gains は空でない dict である必要があります")
    for key, value in gains.items():
        if key not in IMPROVEMENT_METRICS:
            raise ValueError(f"改善の根拠にできない指標です: {key!r}（勝率のみでは昇格させません）")
        if not _is_finite_number(value) or value < 0:
            raise ValueError(f"min_gains.{key} は 0 以上の有限数である必要があります: {value!r}")

    return copy.deepcopy(doc)


# {
#   "責務": "固定ベンチマーク局面集合の形式を検査し、正規化した複製と SHA-256 を返す",
#   "処理": ["形式名と版を確認する", "局面の id の重複と空を確認する", "カテゴリが既定の 6 種類だけか確認する",
#           "全カテゴリに 1 局面以上あることを確認する", "sfen が空でなく制御文字を含まないことを確認する",
#           "正規化した JSON の SHA-256 を求める"],
#   "引数": {"doc": "ベンチマーク局面集合の dict"},
#   "戻り値": "(検査済みの複製, SHA-256 の16進文字列) のタプル",
#   "エラー": "形式・カテゴリ・局面が不正な場合 ValueError",
#   "補足": ["SHA-256 は同じ局面集合を再実行できたことの確認に使う", "局面の合法性は検査しない（依存: #200 の局面変換）"]
# }
def load_benchmark_set(doc: Any) -> tuple[dict[str, Any], str]:
    _check_exact_keys(doc, ("format", "version", "set_id", "positions"), "benchmark set")
    if doc["format"] != BENCHMARK_FORMAT or doc["version"] != FORMAT_VERSION:
        raise ValueError(f"未知の形式または版です: {doc['format']!r} v{doc['version']!r}")
    if not isinstance(doc["set_id"], str) or not doc["set_id"]:
        raise ValueError("set_id は空でない文字列である必要があります")
    positions = doc["positions"]
    if not isinstance(positions, list) or not positions:
        raise ValueError("positions は空でない list である必要があります")

    ids: set[str] = set()
    covered: set[str] = set()
    for pos in positions:
        _check_exact_keys(pos, ("id", "category", "sfen"), "positions の要素")
        if not isinstance(pos["id"], str) or not pos["id"]:
            raise ValueError("局面の id は空でない文字列である必要があります")
        if pos["id"] in ids:
            raise ValueError(f"局面の id が重複しています: {pos['id']!r}")
        ids.add(pos["id"])
        if pos["category"] not in BENCHMARK_CATEGORIES:
            raise ValueError(f"未知のカテゴリです: {pos['category']!r}")
        covered.add(pos["category"])
        sfen = pos["sfen"]
        if not isinstance(sfen, str) or not sfen or any(ord(ch) < 32 for ch in sfen):
            raise ValueError(f"sfen は制御文字を含まない空でない文字列である必要があります: {pos['id']!r}")

    missing = [c for c in BENCHMARK_CATEGORIES if c not in covered]
    if missing:
        raise ValueError(f"必須カテゴリの局面がありません: {missing}")

    normalized = copy.deepcopy(doc)
    canonical = json.dumps(normalized, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    return normalized, digest


# {
#   "責務": "対局記録から Profile の指標（防御 4 指標・勝率・対局数）を求める",
#   "処理": ["defense_metrics で major_blunder_rate・catastrophic_rate・survival_length・draw_rate を求める",
#           "勝ちの割合を win_rate として求める"],
#   "引数": {
#     "games": "対局記録の list",
#     "major_cp": "major blunder とみなす悪化量の下限（Profile の thresholds.major_cp）",
#     "catastrophic_cp": "catastrophic とみなす悪化量の下限（Profile の thresholds.catastrophic_cp）"
#   },
#   "戻り値": "n_games, win_rate と defense_metrics の指標を含む dict",
#   "エラー": "入力や引数が不正な場合 ValueError（defense_metrics から伝播する）",
#   "補足": ["false_negative・collapse・over_defense などはラベルが必要なため含まない（依存: #15 BadMoveEvaluator）"]
# }
def katai_metrics(games: list[dict[str, Any]], major_cp: int, catastrophic_cp: int) -> dict[str, Any]:
    metrics = defense_metrics(games, major_cp=major_cp, catastrophic_cp=catastrophic_cp)
    wins = sum(1 for g in games if isinstance(g, dict) and g.get("result") == "win")
    n_games = metrics["n_games"]
    metrics["win_rate"] = wins / n_games if n_games else 0.0
    return metrics


# {
#   "責務": "局面ごとのラベル（真偽値）から、ラベルを要する安全指標と過剰防御率を率として求める",
#   "処理": ["各記録に指定した指標名のフラグが bool であることを確認する", "指標ごとに真の件数を数える",
#           "件数を記録数で割った率を求める"],
#   "引数": {
#     "records": "局面ごとのラベル dict の list（各 dict は metric_names の各指標について真偽値を持つ）",
#     "metric_names": "求める指標名の tuple（LABEL_METRICS の部分集合）"
#   },
#   "戻り値": "指標名から率（0 から 1）への dict",
#   "エラー": "記録が空、指標名が未知、フラグが欠けるか bool でない場合 ValueError",
#   "補足": ["ラベルの定義（collapse の閾値など）は呼び出し側が決める。本関数は数えるだけ",
#           "欠けたフラグを 0 として扱わない（欠損は拒否する）",
#           "評価器の出力（#15 BadMoveEvaluator）と局面の実行（#200）は対象外"]
# }
def label_rates(records: list[dict[str, Any]], metric_names: tuple[str, ...]) -> dict[str, float]:
    if not records:
        raise ValueError("ラベル付きの記録が空です（率は定義できません）")
    unknown = [m for m in metric_names if m not in LABEL_METRICS]
    if unknown or not metric_names:
        raise ValueError(f"ラベルから求められない指標です、または指定がありません: {unknown or metric_names!r}")
    counts = {name: 0 for name in metric_names}
    for index, record in enumerate(records):
        if not isinstance(record, dict):
            raise ValueError(f"records[{index}] は dict である必要があります: {type(record).__name__}")
        for name in metric_names:
            if name not in record:
                raise ValueError(f"records[{index}] に指標 {name!r} のフラグがありません")
            flag = record[name]
            if not isinstance(flag, bool):
                raise ValueError(f"records[{index}].{name} は bool である必要があります: {flag!r}")
            if flag:
                counts[name] += 1
    return {name: counts[name] / len(records) for name in metric_names}


# {
#   "責務": "AIリーグの rating store 文書（kadoka.rating_store.v1）から、参加者の最新 Rating を Elo として取り出す",
#   "処理": ["ヘッダーと末尾の改行を確認する", "P 行と G 行を tab 区切りで読む", "G 行の連番・結果・数値を検査する",
#           "参加者が最後に関わった G 行の更新後 Rating を求める", "G 行が無い参加者は初期 Rating 1500 とする"],
#   "引数": {
#     "serialized": "rating store の文書（UTF-8 文字列）",
#     "participant_id": "取り出す参加者の ID（空でない文字列）"
#   },
#   "戻り値": "参加者の最新 Rating（float）。指標 dict の elo にそのまま入れられる",
#   "エラー": "形式が不正、参加者が文書に無い、数値が有限でない場合 ValueError",
#   "補足": ["保存済みの更新後 Rating をそのまま使い、対局を再生して検証しない（検証は C++ の deserialize_rating_store が行う）",
#           "league の対局結果の永続化と Scheduler は対象外（依存: LEAGUE_RATING_STORE_V1 の出力）",
#           "初期 Rating 1500 は tools/ai_league の RatingStore の既定値と同じ"]
# }
def league_elo(serialized: str, participant_id: str) -> float:
    if not isinstance(serialized, str) or not isinstance(participant_id, str) or not participant_id:
        raise ValueError("serialized は文字列、participant_id は空でない文字列である必要があります")
    header = LEAGUE_RATING_FORMAT + "\n"
    if not serialized.startswith(header):
        raise ValueError("未知の rating store 形式です（ヘッダーが一致しません）")
    if not serialized.endswith("\n"):
        raise ValueError("rating store は LF で終わる必要があります")

    known = False
    rating: float | None = None
    last_sequence = 0
    for line in serialized[len(header) :].split("\n")[:-1]:
        line = line[:-1] if line.endswith("\r") else line
        if not line:
            raise ValueError("rating store に空行があります")
        fields = line.split("\t")
        if fields[0] == "P":
            if len(fields) != 2 or not fields[1]:
                raise ValueError(f"P 行の形式が不正です: {line!r}")
            if fields[1] == participant_id:
                known = True
        elif fields[0] == "G":
            if len(fields) != 9:
                raise ValueError(f"G 行の項目数が不正です: {line!r}")
            try:
                sequence = int(fields[1])
                black_rating = float(fields[5])
                white_rating = float(fields[7])
            except ValueError as exc:
                raise ValueError(f"G 行の数値が不正です: {line!r}") from exc
            if sequence != last_sequence + 1:
                raise ValueError(f"G 行の連番が飛んでいます: {sequence}")
            last_sequence = sequence
            if fields[4] not in ("black_win", "draw", "white_win"):
                raise ValueError(f"G 行の結果が不正です: {fields[4]!r}")
            if not (_is_finite_number(black_rating) and _is_finite_number(white_rating)):
                raise ValueError(f"G 行の Rating が有限の数ではありません: {line!r}")
            if fields[2] == participant_id:
                rating = black_rating
                known = True
            elif fields[3] == participant_id:
                rating = white_rating
                known = True
        else:
            raise ValueError(f"未知の行種別です: {fields[0]!r}")

    if not known:
        raise ValueError(f"rating store に参加者がありません: {participant_id!r}")
    return LEAGUE_INITIAL_RATING if rating is None else float(rating)


# {
#   "責務": "Champion と Candidate の指標を Profile に従って比べ、昇格か据え置きかを決める",
#   "処理": ["両者の対局数が min_games 以上か確認する（不足は needs_more_games）",
#           "安全規則ごとに悪化幅（候補 - 公式）が max_worsening 以下か確認する",
#           "上限指標（過剰防御率・千日手率）が上限以下か確認する",
#           "改善指標のどれかが min_gains 以上に改善したか確認する",
#           "全部満たせば promote、それ以外は keep_champion とする"],
#   "引数": {
#     "champion": "公式の指標 dict（katai_metrics と入力の指標を含む）",
#     "candidate": "候補の指標 dict",
#     "profile": "load_profile で検査済みの Profile"
#   },
#   "戻り値": "decision（promote / keep_champion / needs_more_games）と checks の一覧を含む dict",
#   "エラー": "必要な指標が無い・有限でない場合 ValueError",
#   "補足": ["勝率が上がっても重大悪手が増えた候補は promote しない", "改善指標が無い候補は勝率だけでは昇格しない"]
# }
def judge_candidate(champion: dict[str, Any], candidate: dict[str, Any], profile: dict[str, Any]) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []

    # 対局数が両者とも下限以上か確認する
    games_ok = min(champion["n_games"], candidate["n_games"]) >= profile["min_games"]
    checks.append(
        {
            "name": "min_games",
            "passed": games_ok,
            "value": min(champion["n_games"], candidate["n_games"]),
            "limit": profile["min_games"],
        }
    )

    # 安全指標の悪化幅が許容内か確認する（値が小さいほど良い指標）
    for rule in profile["safety_rules"]:
        name = rule["metric"]
        cand_value = _metric_value(candidate, name)
        champ_value = _metric_value(champion, name)
        worsening = cand_value - champ_value
        checks.append(
            {
                "name": f"safety:{name}",
                "passed": worsening <= rule["max_worsening"],
                "value": worsening,
                "limit": rule["max_worsening"],
            }
        )

    # 過剰防御率・千日手率が上限以下か確認する
    for name, limit in profile["ceilings"].items():
        value = _metric_value(candidate, name)
        checks.append({"name": f"ceiling:{name}", "passed": value <= limit, "value": value, "limit": limit})

    # 改善指標のどれかが下限以上に改善したか確認する（候補 - 公式）
    improved = []
    for name, min_gain in profile["improvement"]["min_gains"].items():
        gain = _metric_value(candidate, name) - _metric_value(champion, name)
        ok = gain >= min_gain
        if ok:
            improved.append(name)
        checks.append({"name": f"improve:{name}", "passed": ok, "value": gain, "limit": min_gain})
    improvement_ok = bool(improved)

    all_safety_ok = all(c["passed"] for c in checks if c["name"].startswith(("safety:", "ceiling:")))
    if not games_ok:
        decision = "needs_more_games"
    elif all_safety_ok and improvement_ok:
        decision = "promote"
    else:
        decision = "keep_champion"
    return {"decision": decision, "checks": checks}


# {
#   "責務": "指標 dict から 1 つの指標値を有限数として取り出す",
#   "処理": ["キーの存在を確認する", "None と有限でない値を拒否する"],
#   "引数": {"metrics": "指標 dict", "name": "指標名"},
#   "戻り値": "指標の値（float）",
#   "エラー": "指標が無い、None、または有限でない場合 ValueError",
#   "補足": ["survival_length は負けが無い時に None になるため、比較できず拒否する"]
# }
def _metric_value(metrics: dict[str, Any], name: str) -> float:
    if name not in metrics:
        raise ValueError(f"指標がありません: {name}")
    value = metrics[name]
    if not _is_finite_number(value):
        raise ValueError(f"指標が有限の数ではありません: {name}={value!r}")
    return float(value)


# {
#   "責務": "Champion と Candidate の比較結果を見出し付きの Markdown 表にする",
#   "処理": ["判定結果の decision と checks を表にする", "ベンチマーク局面集合の SHA-256 を見出しに書く"],
#   "引数": {
#     "champion": "公式の指標 dict",
#     "candidate": "候補の指標 dict",
#     "profile": "検査済みの Profile",
#     "benchmark_sha256": "ベンチマーク局面集合の SHA-256"
#   },
#   "戻り値": "Markdown の str",
#   "エラー": "判定で ValueError が出た場合はそのまま伝播する",
#   "補足": ["判定は judge_candidate と同じ関数を使い、二重に計算しない"]
# }
def regression_report(
    champion: dict[str, Any], candidate: dict[str, Any], profile: dict[str, Any], benchmark_sha256: str
) -> str:
    result = judge_candidate(champion, candidate, profile)
    lines = [
        "## かたいやつ 防御性能 Regression Report",
        "",
        f"Profile: {profile['profile_id']} / ベンチマーク: {profile['benchmark_set_id']} "
        f"(sha256 {benchmark_sha256})",
        f"判定: **{result['decision']}**",
        "",
        "| 判定項目 | 実測（差・値） | 限界 | 合否 |",
        "| --- | --- | --- | --- |",
    ]
    for check in result["checks"]:
        mark = "合格" if check["passed"] else "不合格"
        lines.append(f"| {check['name']} | {check['value']:.4f} | {check['limit']} | {mark} |")
    lines.append("")
    return "\n".join(lines)
