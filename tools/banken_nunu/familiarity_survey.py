#!/usr/bin/env python3
"""番犬ヌーヌーの familiarity 境界を実測データから確かめる部品（#513、標準ライブラリのみ）。

観測ごとの（anchor からの距離、学習データの visit、専門の優位）を集め、段階（HIGH / MEDIUM / LOW）ごとの件数と平均を出します。
段階の境界が妥当かは「HIGH の平均 ≥ MEDIUM の平均 ≥ LOW の平均」が保たれるかで確かめます。
閾値そのものは決めません。実測データを与えて、結果を見て決めます（閾値の既定値は banken_nunu_territory.py の仮の値。#202・#513）。
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Sequence

# python3 -I では実行ファイルの場所が import の検索に入らないため、同じ場所の部品を明示して読む（#513）
sys.path.insert(0, str(Path(__file__).resolve().parent))

from banken_nunu_territory import FamiliarityLevel, FamiliarityPolicy, familiarity_score, level_of


# 実測 1 件分。専門を続けた場合の結果（専門の優位）を持つ。
# {
#   "責務": {"SurveySample": "1 手後の観測 1 件の距離・visit と、専門の優位（-1 から 1）を表す"},
#   "フィールド": {
#     "distance": "anchor からの手数の距離（0 以上）",
#     "coverage_visits": "学習データで同じ局面が visit された回数（0 以上）",
#     "outcome": "専門側の結果から fallback 側の結果を引いた値（-1 から 1。正なら専門が優位）"
#   },
#   "エラー": {"ValueError": "距離・visit が負、または outcome が -1 から 1 の範囲外・有限でない時"},
#   "補足": ["outcome の作り方（勝率差・評価値の差など）は実測の設計で決め、この部品は値だけを扱う"]
# }
@dataclass(frozen=True)
class SurveySample:
    distance: int
    coverage_visits: int
    outcome: float

    # {
    #   "責務": {"__post_init__": "観測の値が範囲内かを検査する"},
    #   "処理": ["距離と visit が 0 以上か確かめる", "outcome が有限で -1 から 1 の範囲か確かめる"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        # 距離と visit は負であってはならない
        if self.distance < 0 or self.coverage_visits < 0:
            raise ValueError("distance と coverage_visits は 0 以上が必要です")
        # outcome は有限で、-1 から 1 の範囲が必要
        if not math.isfinite(self.outcome) or not -1.0 <= self.outcome <= 1.0:
            raise ValueError("outcome は -1 から 1 の有限な値が必要です")


# 段階 1 つ分の集計。件数と平均の専門の優位を持つ。
# {
#   "責務": {"LevelSummary": "信頼度の段階ごとの件数と平均の専門の優位を表す"},
#   "フィールド": {
#     "level": "信頼度の段階",
#     "count": "この段階に入った観測の件数",
#     "mean_outcome": "平均の専門の優位（件数が 0 の時は None）"
#   },
#   "補足": ["件数が少ない段階の平均は信頼しない（判定は呼び出し側）"]
# }
@dataclass(frozen=True)
class LevelSummary:
    level: FamiliarityLevel
    count: int
    mean_outcome: float | None


# 実測の集計結果。段階ごとの要約と、境界の単調性の判定を持つ。
# {
#   "責務": {"SurveyReport": "段階の境界が専門の優位の順に並ぶかを、集計と共に表す"},
#   "フィールド": {
#     "levels": "HIGH・MEDIUM・LOW の順の段階ごとの集計",
#     "comparable": "3 段階すべてに観測があり、比べられる時 True",
#     "ordered": "comparable かつ HIGH ≥ MEDIUM ≥ LOW の平均が保たれる時 True（比べられない時は False）"
#   },
#   "補足": ["ordered が False の時は、閾値を見直す材料にする（自動で閾値を変えない）"]
# }
@dataclass(frozen=True)
class SurveyReport:
    levels: tuple[LevelSummary, ...]
    comparable: bool
    ordered: bool


# 観測の列を段階ごとに集計し、境界の単調性を確かめる。
# {
#   "責務": {"survey_familiarity": "観測を familiarity の段階に分けて件数と平均を求め、境界の単調性を確かめる"},
#   "処理": ["各観測の score を familiarity_score で求める", "level_of で段階に分ける", "段階ごとに件数と平均の outcome を求める", "3 段階が比べられる時は HIGH ≥ MEDIUM ≥ LOW の平均を確かめる"],
#   "引数": {"samples": "実測の観測の列", "policy": "判定しきい値"},
#   "戻り値": {"report": "段階ごとの集計と単調性の判定"},
#   "補足": ["平均は小数 6 桁で丸める", "観測が空でも例外にせず、comparable と ordered を False にする"]
# }
def survey_familiarity(samples: Sequence[SurveySample], policy: FamiliarityPolicy) -> SurveyReport:
    # 段階ごとの件数と合計を集める（HIGH・MEDIUM・LOW の順）
    counts = {level: 0 for level in (FamiliarityLevel.HIGH, FamiliarityLevel.MEDIUM, FamiliarityLevel.LOW)}
    totals = {level: 0.0 for level in counts}
    for sample in samples:
        score = familiarity_score(sample.distance, sample.coverage_visits, policy)
        level = level_of(score, policy)
        counts[level] += 1
        totals[level] += sample.outcome
    # 段階ごとの要約を作る（件数 0 の平均は None）
    summaries = tuple(
        LevelSummary(level, counts[level], round(totals[level] / counts[level], 6) if counts[level] else None)
        for level in counts
    )
    # 3 段階が揃って初めて比べられる
    comparable = all(counts[level] > 0 for level in counts)
    means = [summary.mean_outcome for summary in summaries]
    ordered = comparable and means[0] >= means[1] >= means[2]
    return SurveyReport(levels=summaries, comparable=comparable, ordered=ordered)


# JSON Lines の 1 行を観測に変換する。
# {
#   "責務": {"parse_sample_line": "JSON Lines の 1 行を SurveySample にする"},
#   "引数": {"line": "distance・coverage_visits・outcome を持つ JSON オブジェクトの 1 行"},
#   "戻り値": {"sample": "変換した観測"},
#   "エラー": {"ValueError": "項目が無い、形式が違う、範囲外の時"}
# }
def parse_sample_line(line: str) -> SurveySample:
    try:
        data = json.loads(line)
    except json.JSONDecodeError as error:
        raise ValueError(f"JSON として読めません: {error}") from error
    if not isinstance(data, dict):
        raise ValueError("1 行は JSON オブジェクトが必要です")
    missing = [key for key in ("distance", "coverage_visits", "outcome") if key not in data]
    if missing:
        raise ValueError(f"項目が足りません: {', '.join(missing)}")
    # 整数の項目は bool を除いて int だけを受け付ける
    for key in ("distance", "coverage_visits"):
        if isinstance(data[key], bool) or not isinstance(data[key], int):
            raise ValueError(f"{key} は整数が必要です")
    if isinstance(data["outcome"], bool) or not isinstance(data["outcome"], (int, float)):
        raise ValueError("outcome は数値が必要です")
    return SurveySample(int(data["distance"]), int(data["coverage_visits"]), float(data["outcome"]))


# 実測の JSON Lines を読んで集計を表示する（コマンドライン入口）。
# {
#   "責務": {"main": "JSON Lines の実測ファイルを読み、段階ごとの集計を JSON で標準出力に書く"},
#   "処理": ["引数を読む", "空行を除いて観測に変換する", "survey_familiarity で集計する", "結果を JSON で表示する"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"exit_code": "成功は 0、入力の誤りは 1"},
#   "エラー": {"ValueError": "入力の 1 行が不正な時は標準エラーに出して 1 を返す"},
#   "補足": ["閾値の既定値は FamiliarityPolicy の既定値を使い、--high などで上書きできる"]
# }
def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="familiarity の段階境界を実測データから集計する（#513）")
    parser.add_argument("input", type=Path, help="観測の JSON Lines ファイル")
    parser.add_argument("--high", type=float, default=FamiliarityPolicy().high_threshold)
    parser.add_argument("--low", type=float, default=FamiliarityPolicy().low_threshold)
    parser.add_argument("--max-distance", type=int, default=FamiliarityPolicy().max_distance)
    parser.add_argument("--min-coverage", type=int, default=FamiliarityPolicy().min_coverage)
    args = parser.parse_args(argv)
    try:
        policy = FamiliarityPolicy(args.high, args.low, args.max_distance, args.min_coverage)
        with args.input.open(encoding="utf-8") as handle:
            samples = [parse_sample_line(line) for line in handle if line.strip()]
    except (OSError, ValueError) as error:
        print(f"入力の誤り: {error}", file=sys.stderr)
        return 1
    report = survey_familiarity(samples, policy)
    output = {
        "policy": {
            "high": policy.high_threshold,
            "low": policy.low_threshold,
            "max_distance": policy.max_distance,
            "min_coverage": policy.min_coverage,
        },
        "levels": [{"level": s.level.value, "count": s.count, "mean_outcome": s.mean_outcome} for s in report.levels],
        "comparable": report.comparable,
        "ordered": report.ordered,
    }
    print(json.dumps(output, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
