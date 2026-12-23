#!/usr/bin/env python3
"""かたいやつの防御性能 Profile v1、固定ベンチマーク形式、Champion 昇格判定（標準ライブラリのみ）。

対局記録から防御性能の指標を集計し、候補が公式（Champion）を置き換えてよいかを純粋関数で判定する。
指標の基本4種（major_blunder_rate・catastrophic_rate・survival_length・draw_rate）は
同じディレクトリの defense_metrics.py を再利用する。学習・対局の実行・Core の局面検査は行わない。

使い方:
  from katai_defense_profile import DefenseProfile, evaluate_promotion, build_regression_report
  result = evaluate_promotion(champion_games, candidate_games, DefenseProfile())
  print(build_regression_report(result))

判定の結果は "promote" / "keep_champion" / "needs_more_games" のいずれかです。
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "かたいやつの防御性能 Profile・固定ベンチマーク形式・Champion 昇格判定を純粋関数として提供する（モジュール全体）",
#   "処理": ["Profile の値を検査して文書との相互変換を行う", "対局記録から指標と得点率を集計する",
#           "昇格条件を順に判定して決定を返す", "判定結果を Markdown の回帰レポートにする",
#           "固定ベンチマーク局面の文書を検査する"],
#   "引数": "なし（公開関数に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "不正な入力や値は ValueError",
#   "補足": ["標準ライブラリのみを使う", "判定の閾値は既存の類似実装（CHAMPION_GATE・defense_metrics）の桁に合わせる",
#           "依存する指標は UNIMPLEMENTED_CRITERIA に依存先つきで列挙し、判定に含めない"]
# }
from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Any

import defense_metrics as dm

PROFILE_FORMAT = "kadoka.katai_defense_profile"
PROFILE_VERSION = 1
BENCHMARK_FORMAT = "kadoka.katai_defense_benchmark"
BENCHMARK_VERSION = 1

# 固定ベンチマーク局面の分類。通常の対局だけでなく、危険な局面を分けて持つ
BENCHMARK_CATEGORIES = (
    "normal",
    "check_sequence",
    "defensive_move",
    "material_gain_king_danger",
    "tactical_refutation",
    "all_candidates_bad",
    "winning_but_risky",
)

# 判定に含めない指標。依存先を明記し、回帰レポートにも出す
UNIMPLEMENTED_CRITERIA = [
    {"name": "false_negative_rate", "reason": "未実装（依存: #198 学習 BadMoveEvaluator と悪手教師データ、#15 評価I/F）"},
    {"name": "eval_collapse_frequency", "reason": "未実装（依存: 対局評価の評価値列。#200 採用条件の基盤）"},
    {"name": "king_safety_collapse_rate", "reason": "未実装（依存: Core の玉の安全度の算出）"},
    {"name": "material_blunder_rate", "reason": "未実装（依存: Core の駒得・駒損の算出）"},
    {"name": "forced_loss_entry_rate", "reason": "未実装（依存: Core の詰み・必敗の判定）"},
    {"name": "over_defense_rate", "reason": "未実装（依存: 対局評価の勝機変換の記録）"},
    {"name": "worst_case_quantile", "reason": "未実装（依存: 対局評価の局面別の結果）"},
    {"name": "elo", "reason": "未実装（依存: リーグ評価の rating 入力）"},
    {"name": "inference_time_memory", "reason": "未実装（依存: 推論計測の基盤）"},
]


# {
#   "責務": "整数（bool を除く）であることを確認する",
#   "処理": ["bool を除外して int かを確認する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": "整数なら True",
#   "補足": ["bool は int の派生型なので別に弾く"]
# }
def _is_int(value: Any) -> bool:
    # bool は整数として扱わない
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": "数値（bool を除く）が有限で、0 以上 1 以下の割合であることを確認する",
#   "処理": ["数値型かを確認する", "NaN と無限大を拒否する", "0 以上 1 以下かを確認する"],
#   "引数": {"name": "項目名（エラー文に使う）", "value": "検査する値"},
#   "戻り値": "なし（不正な場合は例外を送出する）",
#   "エラー": "不正な場合 ValueError",
#   "補足": ["割合は小数で表す"]
# }
def _check_rate(name: str, value: Any) -> None:
    # 数値型であることを確認する
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} は数値である必要があります: {value!r}")
    # 有限で 0 以上 1 以下であることを確認する
    if not math.isfinite(value) or not 0.0 <= value <= 1.0:
        raise ValueError(f"{name} は 0 以上 1 以下の有限値である必要があります: {value!r}")


# {
#   "責務": "整数の閾値が 1 以上であることを確認する",
#   "処理": ["bool を除いて int かを確認する", "1 以上かを確認する"],
#   "引数": {"name": "項目名（エラー文に使う）", "value": "検査する値"},
#   "戻り値": "なし（不正な場合は例外を送出する）",
#   "エラー": "不正な場合 ValueError",
#   "補足": ["対局数の下限は 0 を許さない（対局数 0 の候補が昇格しないため）"]
# }
def _check_positive_int(name: str, value: Any) -> None:
    # 整数で 1 以上であることを確認する
    if not _is_int(value) or value < 1:
        raise ValueError(f"{name} は 1 以上の整数である必要があります: {value!r}")


# {
#   "責務": "Champion 昇格判定の閾値をまとめる Profile",
#   "フィールド": {
#     "min_games": "判定に必要な最少対局数（公式と候補の両方）",
#     "min_score_rate": "候補の得点率の下限（勝ち1・引き分け0.5・負け0）",
#     "max_draw_rate": "候補の引き分け（千日手）率の上限",
#     "max_major_blunder_regression": "重大悪手率の許容悪化幅（候補 - 公式）",
#     "max_catastrophic_regression": "壊滅的悪手率の許容悪化幅（候補 - 公式）",
#     "major_cp": "重大悪手とみなす評価値の悪化量",
#     "catastrophic_cp": "壊滅的悪手とみなす評価値の悪化量"
#   },
#   "副作用": "なし（値を保持するだけ）",
#   "エラー": "__post_init__ で不正な値は ValueError",
#   "補足": ["既定値の根拠は doc/ai/katai_yatsu/DEFENSE_BENCHMARK_PROFILE_V1.md を参照"]
# }
@dataclass(frozen=True)
class DefenseProfile:
    # 判定に必要な最少対局数（#201。CHAMPION_GATE の対局数の下限と同じ 1 以上の整数で、桁は 100）
    min_games: int = 100
    # 候補の得点率の下限（#201。CHAMPION_GATE の既定 0.5 と同じ）
    min_score_rate: float = 0.5
    # 候補の引き分け（千日手）率の上限（#201。得点率と同じ 0.5 を上限にする）
    max_draw_rate: float = 0.5
    # 重大悪手率の許容悪化幅（#201。Champion より悪化させない）
    max_major_blunder_regression: float = 0.0
    # 壊滅的悪手率の許容悪化幅（#201。Champion より悪化させない）
    max_catastrophic_regression: float = 0.0
    # 重大悪手とみなす悪化量（既存 defense_metrics の既定 300 と同じ）
    major_cp: int = dm.DEFAULT_MAJOR_CP
    # 壊滅的悪手とみなす悪化量（既存 defense_metrics の既定 1000 と同じ）
    catastrophic_cp: int = dm.DEFAULT_CATASTROPHIC_CP

    # {
    #   "責務": {"__post_init__": "Profile の各値が許される範囲にあるかを確認する"},
    #   "処理": ["対局数の下限を 1 以上の整数として確認する", "割合の閾値を 0 以上 1 以下で確認する",
    #           "評価値の閾値を整数で確認する"],
    #   "戻り値": "なし",
    #   "エラー": "不正な値は ValueError"
    # }
    def __post_init__(self) -> None:
        # 対局数の下限を確認する
        _check_positive_int("min_games", self.min_games)
        # 割合の閾値を確認する
        _check_rate("min_score_rate", self.min_score_rate)
        _check_rate("max_draw_rate", self.max_draw_rate)
        # 許容悪化幅は 0 以上にする
        _check_rate("max_major_blunder_regression", self.max_major_blunder_regression)
        _check_rate("max_catastrophic_regression", self.max_catastrophic_regression)
        # 評価値の閾値を整数で確認する
        if not _is_int(self.major_cp):
            raise ValueError(f"major_cp は整数である必要があります: {self.major_cp!r}")
        if not _is_int(self.catastrophic_cp):
            raise ValueError(f"catastrophic_cp は整数である必要があります: {self.catastrophic_cp!r}")


# {
#   "責務": "Profile を文書（dict）にする",
#   "処理": ["形式名と版を付ける", "全フィールドを固定の順で並べる"],
#   "引数": {"profile": "変換する Profile"},
#   "戻り値": "format・version・各フィールドを持つ dict",
#   "副作用": "なし",
#   "補足": ["読み込み側の profile_from_dict と対で使う"]
# }
def profile_to_dict(profile: DefenseProfile) -> dict[str, Any]:
    # 形式名と版を付けて、フィールドを固定順で並べる
    return {
        "format": PROFILE_FORMAT,
        "version": PROFILE_VERSION,
        "min_games": profile.min_games,
        "min_score_rate": profile.min_score_rate,
        "max_draw_rate": profile.max_draw_rate,
        "max_major_blunder_regression": profile.max_major_blunder_regression,
        "max_catastrophic_regression": profile.max_catastrophic_regression,
        "major_cp": profile.major_cp,
        "catastrophic_cp": profile.catastrophic_cp,
    }


# {
#   "責務": "文書（dict）から Profile を復元する",
#   "処理": ["形式名と版を確認する", "キーの集合が一致するかを確認する", "値を検査して Profile を作る"],
#   "引数": {"doc": "profile_to_dict が作った dict"},
#   "戻り値": "復元した DefenseProfile",
#   "エラー": "形式名・版・キーが不一致、または値が不正なら ValueError",
#   "補足": ["未知のキーは拒否する"]
# }
def profile_from_dict(doc: Any) -> DefenseProfile:
    # dict であることを確認する
    if not isinstance(doc, dict):
        raise ValueError(f"Profile は dict である必要があります: {type(doc).__name__}")
    # 形式名と版を確認する
    if doc.get("format") != PROFILE_FORMAT or doc.get("version") != PROFILE_VERSION:
        raise ValueError(f"未知の Profile 形式です: format={doc.get('format')!r} version={doc.get('version')!r}")
    # 期待するキーと一致するかを確認する（余分なキー・欠けたキーを拒否する）
    expected = set(profile_to_dict(DefenseProfile()).keys()) - {"format", "version"}
    fields = {k: v for k, v in doc.items() if k not in ("format", "version")}
    if set(fields.keys()) != expected:
        raise ValueError(f"Profile のキーが一致しません: 余分={sorted(set(fields) - expected)} 欠落={sorted(expected - set(fields))}")
    return DefenseProfile(**fields)


# {
#   "責務": "対局記録から、判定に使う指標（基本4種と得点率）を集計する",
#   "処理": ["defense_metrics で基本4種を求める（入力の検査を含む）", "勝ち・引き分けの数から得点率を求める"],
#   "引数": {"games": "対局記録の list", "profile": "悪化量のしきい値を持つ Profile"},
#   "戻り値": "n_games・major_blunder_rate・catastrophic_rate・survival_length・draw_rate・score_rate を持つ dict",
#   "エラー": "対局記録が不正な場合 ValueError（defense_metrics から伝播する）",
#   "補足": ["対局 0 件の得点率は 0.0"]
# }
def summarize_games(games: list[dict[str, Any]], profile: DefenseProfile) -> dict[str, Any]:
    # 基本4種を既存の集計で求める（不正な入力はここで拒否される）
    metrics = dm.defense_metrics(games, major_cp=profile.major_cp, catastrophic_cp=profile.catastrophic_cp)
    # 勝ち・引き分けを数えて得点率にする（勝ち1、引き分け0.5、負け0）
    wins = sum(1 for g in games if g["result"] == "win")
    draws = sum(1 for g in games if g["result"] == "draw")
    n = metrics["n_games"]
    score_rate = (wins + 0.5 * draws) / n if n else 0.0
    return {**metrics, "score_rate": score_rate}


# {
#   "責務": "判定項目 1 件を作る",
#   "処理": ["名前・合否・実測値・閾値・比較記号・理由を並べる"],
#   "引数": {
#     "name": "判定項目の名前",
#     "passed": "合格かどうか",
#     "measured": "実測値（計測できない時は None）",
#     "threshold": "閾値",
#     "comparison": "比較記号（>= または <=）",
#     "reason": "理由の短い説明"
#   },
#   "戻り値": "判定項目の dict",
#   "副作用": "なし",
#   "補足": ["回帰レポートと決定文書で同じ形を使う"]
# }
def _criterion(name: str, passed: bool, measured: float | None, threshold: float | None, comparison: str, reason: str) -> dict[str, Any]:
    # 判定項目を固定の形で返す
    return {
        "name": name,
        "passed": passed,
        "measured": measured,
        "threshold": threshold,
        "comparison": comparison,
        "reason": reason,
    }


# {
#   "責務": "候補を公式（Champion）と比べ、昇格・据え置き・追加対局のいずれかを決める",
#   "処理": ["両者の指標を集計する", "対局数が下限未満なら needs_more_games とする",
#           "得点率・生存手数を比べる", "重大悪手率・壊滅的悪手率が許容内か確かめる",
#           "引き分け率が上限内か確かめる", "全項目が合格なら promote、そうでなければ keep_champion とする"],
#   "引数": {
#     "champion_games": "公式の対局記録の list",
#     "candidate_games": "候補の対局記録の list",
#     "profile": "判定条件（省略時は DefenseProfile() の既定値）"
#   },
#   "戻り値": "decision・criteria（判定項目の list）・champion・candidate・profile を持つ dict",
#   "副作用": "なし（純粋関数）",
#   "エラー": "対局記録が不正な場合 ValueError",
#   "補足": ["生存手数が計測できない（負けの対局が無い）時は、安全側に倒して不合格にする",
#           "依存する指標は判定に含めず、回帰レポートで未実装として示す"]
# }
def evaluate_promotion(
    champion_games: list[dict[str, Any]],
    candidate_games: list[dict[str, Any]],
    profile: DefenseProfile | None = None,
) -> dict[str, Any]:
    # 既定の Profile を使う
    if profile is None:
        profile = DefenseProfile()
    champ = summarize_games(champion_games, profile)
    cand = summarize_games(candidate_games, profile)

    criteria: list[dict[str, Any]] = []

    # 対局数が両者とも下限以上かを確認する（最初に判定し、不足なら追加対局にする）
    smaller = min(champ["n_games"], cand["n_games"])
    criteria.append(
        _criterion(
            "games_sufficient",
            smaller >= profile.min_games,
            float(smaller),
            float(profile.min_games),
            ">=",
            "公式と候補の対局数が下限以上である",
        )
    )

    # 得点率の下限を確認する（主指標）
    criteria.append(
        _criterion(
            "score_rate",
            cand["score_rate"] >= profile.min_score_rate,
            cand["score_rate"],
            profile.min_score_rate,
            ">=",
            "候補の得点率が下限以上である",
        )
    )

    # 生存手数が公式以上かを確認する（計測できない時は安全側に不合格）
    if cand["survival_length"] is None or champ["survival_length"] is None:
        criteria.append(_criterion("survival_length", False, cand["survival_length"], champ["survival_length"], ">=", "生存手数が計測できない（負けの対局が無い）"))
    else:
        criteria.append(
            _criterion(
                "survival_length",
                cand["survival_length"] >= champ["survival_length"],
                cand["survival_length"],
                champ["survival_length"],
                ">=",
                "候補の平均生存手数が公式以上である",
            )
        )

    # 重大悪手率と壊滅的悪手率が、公式より許容幅を超えて悪化していないかを確認する
    criteria.append(
        _criterion(
            "major_blunder_rate",
            cand["major_blunder_rate"] <= champ["major_blunder_rate"] + profile.max_major_blunder_regression,
            cand["major_blunder_rate"],
            champ["major_blunder_rate"] + profile.max_major_blunder_regression,
            "<=",
            "重大悪手率が公式からの許容悪化幅内である",
        )
    )
    criteria.append(
        _criterion(
            "catastrophic_rate",
            cand["catastrophic_rate"] <= champ["catastrophic_rate"] + profile.max_catastrophic_regression,
            cand["catastrophic_rate"],
            champ["catastrophic_rate"] + profile.max_catastrophic_regression,
            "<=",
            "壊滅的悪手率が公式からの許容悪化幅内である",
        )
    )

    # 引き分け（千日手）率が上限内かを確認する
    criteria.append(
        _criterion(
            "draw_rate",
            cand["draw_rate"] <= profile.max_draw_rate,
            cand["draw_rate"],
            profile.max_draw_rate,
            "<=",
            "候補の引き分け率が上限以下である",
        )
    )

    # 決定の優先順位: 対局数不足 → needs_more_games、全項目合格 → promote、それ以外 → keep_champion
    if not criteria[0]["passed"]:
        decision = "needs_more_games"
    elif all(c["passed"] for c in criteria):
        decision = "promote"
    else:
        decision = "keep_champion"

    return {
        "decision": decision,
        "criteria": criteria,
        "champion": champ,
        "candidate": cand,
        "profile": profile_to_dict(profile),
    }


# {
#   "責務": "判定結果を Markdown の回帰レポートにする",
#   "処理": ["決定と判定項目の表を組み立てる", "実測値を小数4桁、計測できない値を「-」で書く",
#           "判定に含めていない未実装の指標を依存先つきで並べる"],
#   "引数": {"evaluation": "evaluate_promotion の戻り値"},
#   "戻り値": "見出し・決定・表・未実装一覧を含む str",
#   "副作用": "なし",
#   "エラー": "evaluation の形が不正なら KeyError（呼び出し側の誤り）",
#   "補足": ["表の指標名は英語の識別子をそのまま使う"]
# }
def build_regression_report(evaluation: dict[str, Any]) -> str:
    # 判定項目を1行ずつ表にする
    rows = []
    for c in evaluation["criteria"]:
        measured = "-" if c["measured"] is None else f"{c['measured']:.4f}"
        threshold = "-" if c["threshold"] is None else f"{c['threshold']:.4f}"
        status = "合格" if c["passed"] else "不合格"
        rows.append(f"| {c['name']} | {status} | {measured} | {c['comparison']} {threshold} | {c['reason']} |")
    # 未実装の指標を依存先つきで並べる
    pending = [f"- {u['name']}: {u['reason']}" for u in UNIMPLEMENTED_CRITERIA]
    lines = [
        "## かたいやつ防御性能 回帰レポート",
        "",
        f"決定: {evaluation['decision']}",
        "",
        "| 判定項目 | 合否 | 実測値 | 条件 | 理由 |",
        "| --- | --- | --- | --- | --- |",
        *rows,
        "",
        "### 未実装（判定に含めない）",
        "",
        *pending,
        "",
    ]
    return "\n".join(lines)


# {
#   "責務": "固定ベンチマーク局面の文書（dict）の形式を検査する",
#   "処理": ["形式名・版・キーの集合を確認する", "positions が空でない list かを確認する",
#           "各局面の id・category・sfen を検査する", "id の重複を拒否する"],
#   "引数": {"doc": "ベンチマーク局面の文書"},
#   "戻り値": "検査を通った文書（同じ内容の新しい dict）",
#   "副作用": "なし",
#   "エラー": "形式が不正な場合 ValueError",
#   "補足": ["sfen の文法の検査は Core の役目で、本関数は空でない文字列かだけを見る（依存: Core の SFEN 解析）"]
# }
def validate_benchmark_set(doc: Any) -> dict[str, Any]:
    # dict であることと、形式名・版・キーの集合を確認する
    if not isinstance(doc, dict):
        raise ValueError(f"ベンチマーク局面は dict である必要があります: {type(doc).__name__}")
    if set(doc.keys()) != {"format", "version", "positions"}:
        raise ValueError(f"ベンチマーク局面のキーが不正です: {sorted(doc.keys())}")
    if doc["format"] != BENCHMARK_FORMAT or doc["version"] != BENCHMARK_VERSION:
        raise ValueError(f"未知のベンチマーク形式です: format={doc['format']!r} version={doc['version']!r}")
    positions = doc["positions"]
    if not isinstance(positions, list) or not positions:
        raise ValueError("positions は 1 件以上の list である必要があります")

    seen: set[str] = set()
    normalized: list[dict[str, str]] = []
    for i, pos in enumerate(positions):
        # 各局面が dict で、キーの集合が一致することを確認する
        if not isinstance(pos, dict) or set(pos.keys()) != {"id", "category", "sfen"}:
            raise ValueError(f"positions[{i}] は id・category・sfen を持つ dict である必要があります")
        pid, category, sfen = pos["id"], pos["category"], pos["sfen"]
        # id は 1 文字以上 64 文字以下、制御文字なし、重複なし
        if not isinstance(pid, str) or not 1 <= len(pid) <= 64 or _has_control(pid):
            raise ValueError(f"positions[{i}].id が不正です: {pid!r}")
        if pid in seen:
            raise ValueError(f"positions[{i}].id が重複しています: {pid!r}")
        seen.add(pid)
        # 分類は既知の値に限る
        if category not in BENCHMARK_CATEGORIES:
            raise ValueError(f"positions[{i}].category は {BENCHMARK_CATEGORIES} のいずれかです: {category!r}")
        # sfen は空でない文字列で、制御文字を含まない
        if not isinstance(sfen, str) or not sfen or _has_control(sfen):
            raise ValueError(f"positions[{i}].sfen が不正です: {sfen!r}")
        normalized.append({"id": pid, "category": category, "sfen": sfen})

    return {"format": BENCHMARK_FORMAT, "version": BENCHMARK_VERSION, "positions": normalized}


# {
#   "責務": "文字列に制御文字（U+0000 から U+001F と U+007F）が含まれるかを確認する",
#   "処理": ["各文字の code point を調べる"],
#   "引数": {"text": "検査する文字列"},
#   "戻り値": "制御文字が1つでもあれば True",
#   "副作用": "なし",
#   "補足": ["改行やタブも制御文字として拒否する"]
# }
def _has_control(text: str) -> bool:
    # 制御文字の有無を確かめる
    return any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in text)
