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


# 閾値の候補 1 組が採用できなかった理由。
# {
#   "責務": {"CandidateRejection": "閾値の候補のうち、採用できなかった組と理由を表す"},
#   "フィールド": {
#     "high": "候補の high_threshold",
#     "low": "候補の low_threshold",
#     "reason": "採用できなかった理由（文字列）"
#   },
#   "補足": ["理由は人が読む文言で、判定の分岐には使わない"]
# }
@dataclass(frozen=True)
class CandidateRejection:
    high: float
    low: float
    reason: str


# 閾値の決定結果。採用した組（無ければ None）と、採用できなかった候補を持つ。
# {
#   "責務": {"ThresholdChoice": "閾値の候補から採用した組と、その分離の大きさを表す"},
#   "フィールド": {
#     "policy": "採用した FamiliarityPolicy（適格な候補が無ければ None。既定値は変えない）",
#     "separation": "採用した組の HIGH の平均 - LOW の平均（採用が無ければ None）",
#     "rejected": "採用できなかった候補と理由の列"
#   },
#   "補足": ["適格な候補が無い時は、仮の値を実測の代わりに使わず None のまま返す（#202・#513）"]
# }
@dataclass(frozen=True)
class ThresholdChoice:
    policy: FamiliarityPolicy | None
    separation: float | None
    rejected: tuple[CandidateRejection, ...]


# 閾値の候補から、実測で適格かつ段階差が最大の組を選ぶ（決定の規則は #513）。
# {
#   "責務": {"choose_thresholds": "実測の観測から、閾値の候補の中で規則に従う組を 1 つ選ぶ"},
#   "処理": [
#     "low が high 以下の組だけを候補にする（違反は理由を付けて rejected に入れる）",
#     "各組で survey_familiarity を行う",
#     "適格は comparable かつ ordered かつ 3 段階すべての件数が min_level_count 以上の組",
#     "適格の中で HIGH の平均 - LOW の平均（separation）が最大の組を選ぶ",
#     "同点は high が大きい組、次に low が大きい組を選ぶ（より厳しい HIGH を優先する安全側の規則）"
#   ],
#   "引数": {
#     "samples": "実測の観測の列",
#     "high_candidates": "候補の high_threshold の列",
#     "low_candidates": "候補の low_threshold の列",
#     "base": "距離・visit の基準に使う FamiliarityPolicy（閾値は候補で置き換える）",
#     "min_level_count": "段階ごとに必要な最小の件数（1 以上）"
#   },
#   "戻り値": {"choice": "採用した組と、採用できなかった候補"},
#   "エラー": {"ValueError": "min_level_count が 1 未満の時"},
#   "補足": [
#     "min_level_count の既定値 30 は、段階の平均の揺れを抑える下限の目安（#513。実測の分散を見て見直す）",
#     "分離の最大化は端の閾値を選びやすいため、件数の下限で小さい段階の平均を除く（#513）",
#     "候補の組は呼び出し側が与える（この部品は候補の範囲を決めない。範囲の決め方は実測の設計で #513）"
#   ]
# }
def choose_thresholds(
    samples: Sequence[SurveySample],
    high_candidates: Sequence[float],
    low_candidates: Sequence[float],
    base: FamiliarityPolicy,
    min_level_count: int,
) -> ThresholdChoice:
    if min_level_count < 1:
        raise ValueError("min_level_count は 1 以上が必要です")
    rejected: list[CandidateRejection] = []
    best: tuple[tuple[float, float, float], FamiliarityPolicy, float] | None = None
    for high in high_candidates:
        for low in low_candidates:
            # 閾値の組は FamiliarityPolicy の検査（範囲・low が high 以下）に従う
            try:
                policy = FamiliarityPolicy(high, low, base.max_distance, base.min_coverage)
            except ValueError as error:
                rejected.append(CandidateRejection(high, low, str(error)))
                continue
            report = survey_familiarity(samples, policy)
            if not report.comparable:
                rejected.append(CandidateRejection(high, low, "3 段階に観測が揃わない"))
                continue
            if not report.ordered:
                rejected.append(CandidateRejection(high, low, "HIGH ≥ MEDIUM ≥ LOW の平均が保たれない"))
                continue
            counts = {summary.level: summary.count for summary in report.levels}
            short = [level.value for level, count in counts.items() if count < min_level_count]
            if short:
                rejected.append(CandidateRejection(high, low, f"件数が {min_level_count} 件未満の段階がある: {', '.join(short)}"))
                continue
            means = {summary.level: summary.mean_outcome for summary in report.levels}
            separation = round(means[FamiliarityLevel.HIGH] - means[FamiliarityLevel.LOW], 6)
            # 比べる鍵は（分離、high、low）の順に大きい組を選ぶ
            key = (separation, high, low)
            if best is None or key > best[0]:
                best = (key, policy, separation)
    if best is None:
        return ThresholdChoice(policy=None, separation=None, rejected=tuple(rejected))
    return ThresholdChoice(policy=best[1], separation=best[2], rejected=tuple(rejected))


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
#   "補足": ["閾値の既定値は FamiliarityPolicy の既定値を使い、--high などで上書きできる", "--high-candidates と --low-candidates を両方指定すると choose_thresholds で閾値を決め、decision を出す（#513）"]
# }
def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="familiarity の段階境界を実測データから集計する（#513）")
    parser.add_argument("input", type=Path, help="観測の JSON Lines ファイル")
    parser.add_argument("--high", type=float, default=FamiliarityPolicy().high_threshold)
    parser.add_argument("--low", type=float, default=FamiliarityPolicy().low_threshold)
    parser.add_argument("--max-distance", type=int, default=FamiliarityPolicy().max_distance)
    parser.add_argument("--min-coverage", type=int, default=FamiliarityPolicy().min_coverage)
    parser.add_argument("--high-candidates", help="閾値の候補 high のカンマ区切り（指定時は choose_thresholds で決定する）")
    parser.add_argument("--low-candidates", help="閾値の候補 low のカンマ区切り（指定時は choose_thresholds で決定する）")
    parser.add_argument("--min-level-count", type=int, default=30, help="段階ごとの最小件数（決定時のみ使う。#513）")
    args = parser.parse_args(argv)
    deciding = args.high_candidates is not None or args.low_candidates is not None
    try:
        policy = FamiliarityPolicy(args.high, args.low, args.max_distance, args.min_coverage)
        if deciding and (args.high_candidates is None or args.low_candidates is None):
            raise ValueError("--high-candidates と --low-candidates は両方を指定します")
        high_candidates = _parse_candidates(args.high_candidates) if deciding else []
        low_candidates = _parse_candidates(args.low_candidates) if deciding else []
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
    if deciding:
        try:
            choice = choose_thresholds(samples, high_candidates, low_candidates, policy, args.min_level_count)
        except ValueError as error:
            print(f"入力の誤り: {error}", file=sys.stderr)
            return 1
        output["decision"] = {
            "rule": DECISION_RULE,
            "min_level_count": args.min_level_count,
            "adopted": None
            if choice.policy is None
            else {"high": choice.policy.high_threshold, "low": choice.policy.low_threshold, "separation": choice.separation},
            "rejected": [{"high": r.high, "low": r.low, "reason": r.reason} for r in choice.rejected],
        }
    print(json.dumps(output, ensure_ascii=False, indent=2))
    return 0


# 決定の規則の文言（結果の JSON に入れ、後で読む人が規則を追えるようにする。#513）
DECISION_RULE = (
    "適格（3 段階すべて件数 ≥ min_level_count、かつ ordered）の中で HIGH の平均 - LOW の平均が最大の組。"
    "同点は high が大きい組、次に low が大きい組。適格が無ければ採用なし（既定値は変えない）"
)


# カンマ区切りの数値の列を読む。
# {
#   "責務": {"_parse_candidates": "カンマ区切りの閾値候補を float の列にする"},
#   "引数": {"text": "例 \"0.6,0.8\""},
#   "戻り値": {"values": "数値の列"},
#   "エラー": {"ValueError": "空の項目や数値でない項目がある時"}
# }
def _parse_candidates(text: str) -> list[float]:
    values: list[float] = []
    for item in text.split(","):
        try:
            value = float(item)
        except ValueError as error:
            raise ValueError(f"閾値の候補が数値ではありません: {item!r}") from error
        if not math.isfinite(value):
            raise ValueError(f"閾値の候補は有限な値が必要です: {item!r}")
        values.append(value)
    return values


if __name__ == "__main__":
    sys.exit(main())
