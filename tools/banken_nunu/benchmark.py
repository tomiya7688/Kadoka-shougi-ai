#!/usr/bin/env python3
"""番犬ヌーヌーの専用 benchmark と Champion gate（#202 の分割 9、標準ライブラリのみ）。

リーグの対局結果（usi_match の games.jsonl の 1 行）を、番犬の視点の（勝ち数, 対局数）に集計します。
区分（開始の種類・縄張りの段階）ごとの集計、fallback の使用率、gate の判定を行います。
gate の閾値は `tune_gate_threshold` でリーグ結果から自動調整できる入口を持ちます。
引き分けは対局数に数え、勝ち数には数えません（usi_match の summarize の 0.5 点とは別の集計です）。
games.jsonl の対局番号に、番犬側の区分・fallback の数を結び付けるのは `records_from_league` です（区分の付け方は caller が決めます）。
CLI の `main` は、通常学習と OpeningProvider-only の 2 組の games.jsonl と区分の JSONL から、合否の JSON を出します（#516）。
"""

from __future__ import annotations

import argparse
import dataclasses
import json
import math
import sys
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

RESULT_WIN = "win"
RESULT_LOSS = "loss"
RESULT_DRAW = "draw"
ARMS = ("anchor", "full")
DEFAULT_MIN_GAMES = 16  # 仮の値: #202（実測後に定義）
DEFAULT_MIN_WIN_RATE = 0.55  # 仮の値: #202（実測後に定義）
DEFAULT_MAX_FALLBACK_RATE = 0.3  # 仮の値: #202（実測後に定義）
WIN_RATE_STEP = 0.02  # 仮の値: #202（実測後に定義）
WIN_RATE_BOUNDS = (0.5, 0.7)  # 仮の値: #202（実測後に定義）
ZONES = ("CORE", "FRINGE", "OUTSIDE")  # 領域の名前（#202 のコメント 2026-12-16）
BASELINES = ("normal_learning", "opening_provider_only")  # 比べる baseline（#202 の完了条件）
ELO_SCALE = 400.0  # Elo の換算（標準の値）
CORE_MARGIN_ELO = 20.0  # 仮の値: #202（実測後に定義。CORE は専門モデルが baseline に少なくともこの差で勝つ必要がある）


# 1 局分の番犬側の結果。
# {
#   "責務": {"BenchmarkRecord": "1 局の番犬側の結果・区分・fallback の使用を保持する"},
#   "フィールド": {
#     "arm": "開始の種類（anchor か full）",
#     "bucket": "縄張りの段階などの区分（空でない文字列）",
#     "result": "番犬側の結果（win / loss / draw）",
#     "fallback_moves": "番犬が fallback で指した手数（0 以上）",
#     "moves": "番犬が指した手数（0 以上、fallback_moves 以上）"
#   },
#   "エラー": {"ValueError": "区分・結果・手数が不正な時"}
# }
@dataclass(frozen=True)
class BenchmarkRecord:
    arm: str
    bucket: str
    result: str
    fallback_moves: int
    moves: int

    # {
    #   "責務": {"__post_init__": "1 局の値が範囲内か検査する"},
    #   "処理": ["arm が anchor か full か検査する", "bucket が空でないか検査する", "result が win・loss・draw のどれか検査する", "手数が 0 以上で fallback_moves 以下か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if self.arm not in ARMS:
            raise ValueError("arm は anchor か full が必要です")
        if not self.bucket:
            raise ValueError("bucket が空です")
        if self.result not in (RESULT_WIN, RESULT_LOSS, RESULT_DRAW):
            raise ValueError("result は win・loss・draw のどれかが必要です")
        if self.moves < 0 or self.fallback_moves < 0 or self.fallback_moves > self.moves:
            raise ValueError("手数は 0 以上で、fallback_moves は moves 以下が必要です")


# gate の閾値。すべて設定の値で、リーグ結果から更新する（仮の値は #202 の実測後に定義）。
# {
#   "責務": {"GateThresholds": "Champion gate の合格条件（対局数・勝率・fallback の上限）を保持する"},
#   "フィールド": {
#     "min_games": "合格に必要な対局数（1 以上）",
#     "min_win_rate": "合格に必要な勝率（0 以上 1 以下）",
#     "max_fallback_rate": "許す fallback の使用率（0 以上 1 以下）"
#   },
#   "エラー": {"ValueError": "範囲が不正な時"}
# }
@dataclass(frozen=True)
class GateThresholds:
    min_games: int = DEFAULT_MIN_GAMES
    min_win_rate: float = DEFAULT_MIN_WIN_RATE
    max_fallback_rate: float = DEFAULT_MAX_FALLBACK_RATE

    # {
    #   "責務": {"__post_init__": "閾値の範囲を検査する"},
    #   "処理": ["対局数が 1 以上か検査する", "勝率と fallback の上限が 0 以上 1 以下の有限値か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if self.min_games < 1:
            raise ValueError("min_games は 1 以上が必要です")
        for name, value in (("min_win_rate", self.min_win_rate), ("max_fallback_rate", self.max_fallback_rate)):
            if not (math.isfinite(value) and 0.0 <= value <= 1.0):
                raise ValueError(f"{name} は 0 以上 1 以下の有限値が必要です")


# gate の判定結果。合否と、判定に使った値と、落ちた理由を持つ。
# {
#   "責務": {"GateDecision": "Champion gate の合否と根拠を保持する"},
#   "フィールド": {
#     "passed": "合格なら True",
#     "wins": "番犬の勝ち数",
#     "games": "対局数",
#     "win_rate": "勝率（小数 6 桁、対局数 0 なら 0.0）",
#     "fallback_rate": "fallback の使用率（小数 6 桁、手数 0 なら 0.0）",
#     "reasons": "落ちた理由の一覧（合格なら空）"
#   }
# }
@dataclass(frozen=True)
class GateDecision:
    passed: bool
    wins: int
    games: int
    win_rate: float
    fallback_rate: float
    reasons: tuple[str, ...]


# 結果の値を番犬の勝ち・負け・引き分けに直す（a_win / b_win / draw を、番犬が a 側かどうかで読む）。
# {
#   "責務": {"result_for_banken": "games.jsonl の結果記号を番犬側の結果（win / loss / draw）にする"},
#   "引数": {"result": "a_win・b_win・draw のいずれか", "banken_is_a": "番犬が a 側なら True"},
#   "戻り値": {"result": "win・loss・draw のいずれか"},
#   "エラー": {"ValueError": "結果の記号が想定外の時"}
# }
def result_for_banken(result: str, banken_is_a: bool) -> str:
    if result == "draw":
        return RESULT_DRAW
    if result not in ("a_win", "b_win"):
        raise ValueError("結果の記号は a_win・b_win・draw のどれかが必要です")
    a_won = result == "a_win"
    return RESULT_WIN if a_won == banken_is_a else RESULT_LOSS


# 1 局の games.jsonl の記録と区分から、番犬の 1 局分の結果を作る。
# {
#   "責務": {"record_from_game": "games.jsonl の 1 行と区分・fallback の数から BenchmarkRecord を作る"},
#   "処理": ["結果の記号を番犬側の結果にする", "BenchmarkRecord を作って検査する"],
#   "引数": {
#     "game": "games.jsonl の 1 行（result を含む辞書）",
#     "banken_is_a": "番犬が a 側か",
#     "arm": "開始の種類（anchor か full）",
#     "bucket": "区分",
#     "fallback_moves": "番犬が fallback で指した手数",
#     "moves": "番犬が指した手数"
#   },
#   "戻り値": {"record": "1 局分の結果"},
#   "エラー": {"ValueError": "結果の記号や区分などが不正な時"}
# }
def record_from_game(
    game: Mapping[str, object],
    banken_is_a: bool,
    arm: str,
    bucket: str,
    fallback_moves: int,
    moves: int,
) -> BenchmarkRecord:
    result = result_for_banken(str(game.get("result")), banken_is_a)
    return BenchmarkRecord(arm=arm, bucket=bucket, result=result, fallback_moves=fallback_moves, moves=moves)


# 縄張りの段階を領域（ZONES）に対応させる。IN を CORE、NEAR を FRINGE、OUT を OUTSIDE にする（仮の対応: #202）。
# ROUTE は領域に無い情報のため、対応を決めず ValueError にする（仕様不足: #516）。
# {
#   "責務": {"zone_for_state": "TerritoryState の段階を領域の名前にする"},
#   "処理": ["値（IN_TERRITORY など）から対応表を引く", "対応が無い段階（ROUTE など）は ValueError にする"],
#   "引数": {"state": "TerritoryState の値、または同じ文字列"},
#   "戻り値": {"zone": "CORE・FRINGE・OUTSIDE のどれか"},
#   "エラー": {"ValueError": "対応の無い段階（ROUTE・未知の値）の時"}
# }
def zone_for_state(state: object) -> str:
    key = getattr(state, "value", state)
    zones = {"IN_TERRITORY": "CORE", "NEAR_TERRITORY": "FRINGE", "OUT_OF_TERRITORY": "OUTSIDE"}
    if key not in zones:
        raise ValueError(f"段階 {key} は領域に対応しません（ROUTE などは仕様不足のため未対応、#516）")
    return zones[key]


# （勝ち数, 対局数）を数える。引き分けは対局数だけに数える。
# {
#   "責務": {"count_wins": "対象の記録の（勝ち数, 対局数）を数える"},
#   "引数": {"records": "数える対象の記録", "predicate": "対象かどうかの判定（None なら全件）"},
#   "戻り値": {"counts": "（勝ち数, 対局数）"}
# }
def count_wins(records: Iterable[BenchmarkRecord], predicate=None) -> tuple[int, int]:
    wins = 0
    games = 0
    for record in records:
        if predicate is not None and not predicate(record):
            continue
        games += 1
        if record.result == RESULT_WIN:
            wins += 1
    return wins, games


# 全体・開始の種類ごと・区分ごとの（勝ち数, 対局数）を集計する。
# {
#   "責務": {"summarize_benchmark": "リーグ結果を全体・arm・区分ごとの（勝ち数, 対局数）にまとめる"},
#   "処理": ["全体の（勝ち数, 対局数）を数える", "arm ごと・区分ごとに数える", "fallback の手数の合計と全手数の合計から使用率を求める"],
#   "引数": {"records": "1 局分の結果の列"},
#   "戻り値": {
#     "overall": "全体の（勝ち数, 対局数）",
#     "by_arm": "arm ごとの（勝ち数, 対局数）",
#     "by_bucket": "区分ごとの（勝ち数, 対局数）",
#     "fallback_rate": "fallback の使用率（小数 6 桁、手数 0 なら 0.0）"
#   }
# }
def summarize_benchmark(records: Sequence[BenchmarkRecord]) -> dict[str, object]:
    by_arm = {arm: count_wins(records, lambda r, a=arm: r.arm == a) for arm in ARMS}
    buckets = sorted({record.bucket for record in records})
    by_bucket = {bucket: count_wins(records, lambda r, b=bucket: r.bucket == b) for bucket in buckets}
    return {
        "overall": count_wins(records),
        "by_arm": by_arm,
        "by_bucket": by_bucket,
        "fallback_rate": _fallback_rate(records),
    }


# fallback の手数の合計を全手数の合計で割った使用率を求める。
# {
#   "責務": {"_fallback_rate": "fallback の使用率を小数 6 桁で返す"},
#   "引数": {"records": "1 局分の結果の列"},
#   "戻り値": {"rate": "0 以上 1 以下（手数が 0 なら 0.0）"}
# }
def _fallback_rate(records: Sequence[BenchmarkRecord]) -> float:
    total_moves = sum(record.moves for record in records)
    total_fallback = sum(record.fallback_moves for record in records)
    if total_moves == 0:
        return 0.0
    return round(total_fallback / total_moves, 6)


# リーグ結果で Champion gate を判定する。
# {
#   "責務": {"gate_decision": "対局数・勝率・fallback の使用率の条件で合否を決める"},
#   "処理": [
#     "（勝ち数, 対局数）と fallback の使用率を求める",
#     "対局数が min_games 未満なら落とす",
#     "勝率が min_win_rate 未満なら落とす",
#     "fallback の使用率が max_fallback_rate を超えたら落とす",
#     "落ちた理由をすべて書く"
#   ],
#   "引数": {"records": "1 局分の結果の列", "thresholds": "gate の閾値"},
#   "戻り値": {"decision": "合否と根拠"}
# }
def gate_decision(records: Sequence[BenchmarkRecord], thresholds: GateThresholds) -> GateDecision:
    wins, games = count_wins(records)
    win_rate = round(wins / games, 6) if games else 0.0
    fallback_rate = _fallback_rate(records)
    reasons: list[str] = []
    if games < thresholds.min_games:
        reasons.append(f"対局数が足りません（{games} < {thresholds.min_games}）")
    if win_rate < thresholds.min_win_rate:
        reasons.append(f"勝率が基準に届きません（{win_rate} < {thresholds.min_win_rate}）")
    if fallback_rate > thresholds.max_fallback_rate:
        reasons.append(f"fallback の使用率が上限を超えました（{fallback_rate} > {thresholds.max_fallback_rate}）")
    return GateDecision(
        passed=not reasons,
        wins=wins,
        games=games,
        win_rate=win_rate,
        fallback_rate=fallback_rate,
        reasons=tuple(reasons),
    )


# gate の勝率の基準を、リーグの観測した勝率へ少しずつ寄せる（数値の自動調整の入口）。
# {
#   "責務": {"tune_gate_threshold": "観測した勝率が基準より高ければ基準を step だけ上げ、低ければ下げる"},
#   "処理": [
#     "対局数が 0 なら変えない",
#     "勝率が min_win_rate より大きければ step だけ上げ、小さければ step だけ下げる",
#     "bounds の範囲に収める"
#   ],
#   "引数": {
#     "thresholds": "現在の閾値",
#     "observed": "観測の（勝ち数, 対局数）",
#     "step": "1 回の調整幅（0 より大きい）",
#     "bounds": "min_win_rate の下限と上限の組"
#   },
#   "戻り値": {"thresholds": "調整した新しい GateThresholds（入力は変えない）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "観測の値・step・bounds が不正な時"},
#   "補足": ["基準が観測に追従するため、gate が常に通る・常に落ちる状態を避ける（#202）"]
# }
def tune_gate_threshold(
    thresholds: GateThresholds,
    observed: tuple[int, int],
    step: float = WIN_RATE_STEP,
    bounds: tuple[float, float] = WIN_RATE_BOUNDS,
) -> GateThresholds:
    wins, games = observed
    if wins < 0 or games < 0 or wins > games:
        raise ValueError("勝ち数と対局数が不正です")
    if not (math.isfinite(step) and step > 0.0):
        raise ValueError("step は 0 より大きい有限値が必要です")
    low_bound, high_bound = bounds
    if not (0.0 <= low_bound <= high_bound <= 1.0):
        raise ValueError("bounds は 0 以上 1 以下で下限が上限以下である必要があります")
    if games == 0:
        return thresholds
    rate = wins / games
    moved = thresholds.min_win_rate
    if rate > thresholds.min_win_rate:
        moved += step
    elif rate < thresholds.min_win_rate:
        moved -= step
    clamped = min(high_bound, max(low_bound, moved))
    return dataclasses.replace(thresholds, min_win_rate=clamped)


# 専門モデル（番犬側）の記録から、baseline に対する Elo 差を求める（区分は問わない）。
# {
#   "責務": {"elo_delta": "番犬（専門モデル）側の記録から Elo 差を求める（正なら専門モデルが強い）"},
#   "処理": [
#     "勝ち 1 点・引き分け 0.5 点・負け 0 点で得点を数える",
#     "(得点 + 0.5) / (対局数 + 1) で平滑化した勝率 s を求める",
#     "400 * log10(s / (1 - s)) を求める"
#   ],
#   "引数": {"records": "番犬側の 1 局分の結果の列"},
#   "戻り値": {"elo": "Elo 差（小数 6 桁）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "対局数が 0 の時"},
#   "補足": ["平滑化は全勝や全敗で無限大にしないための方式（#202。実測後に見直す）"]
# }
def elo_delta(records: Sequence[BenchmarkRecord]) -> float:
    games = len(records)
    if games == 0:
        raise ValueError("Elo 差を求めるには対局が 1 局以上必要です")
    points = sum(1.0 if r.result == RESULT_WIN else 0.5 if r.result == RESULT_DRAW else 0.0 for r in records)
    smoothed = (points + 0.5) / (games + 1)
    return round(ELO_SCALE * math.log10(smoothed / (1.0 - smoothed)), 6)


# 専門モデル対 baseline の比較の判定結果。合否と、組ごとの Elo 差と、落ちた理由を持つ。
# {
#   "責務": {"SupremacyDecision": "専門モデルが baseline に勝つかの合否と根拠を保持する"},
#   "フィールド": {
#     "passed": "全ての（baseline, 領域）の組が条件を満たせば True",
#     "elo_deltas": "（baseline, 領域）ごとの Elo 差（対局数が足りない組は None）",
#     "reasons": "落ちた理由の一覧（合格なら空）"
#   }
# }
@dataclass(frozen=True)
class SupremacyDecision:
    passed: bool
    elo_deltas: Mapping[tuple[str, str], float | None]
    reasons: tuple[str, ...]


# 専門モデルが各 baseline・各領域で勝つかを判定する（Specialist Supremacy gate）。
# {
#   "責務": {"supremacy_decision": "領域ごとの Elo 差が条件を満たすかで専門モデルの合否を決める"},
#   "処理": [
#     "baseline の組が BASELINES と一致するか検査する",
#     "各 baseline と各領域（ZONES）の記録を数え、対局数が min_games 未満なら落とす",
#     "CORE は Elo 差が core_margin 以上、それ以外は Elo 差が 0 より大きければ通す",
#     "落ちた理由をすべて書く"
#   ],
#   "引数": {
#     "records_by_baseline": "baseline 名から、その相手との番犬側の記録の列（記録の bucket が領域）",
#     "thresholds": "対局数の下限（min_games）を含む閾値",
#     "core_margin": "CORE で必要な Elo 差"
#   },
#   "戻り値": {"decision": "合否・組ごとの Elo 差・落ちた理由"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "baseline の組や領域の名前が想定外の時、または core_margin が有限でない時"},
#   "補足": ["領域の判定は caller が bucket に入れた値（CORE・FRINGE・OUTSIDE）で行う（#202）"]
# }
def supremacy_decision(
    records_by_baseline: Mapping[str, Sequence[BenchmarkRecord]],
    thresholds: GateThresholds,
    core_margin: float = CORE_MARGIN_ELO,
) -> SupremacyDecision:
    if set(records_by_baseline) != set(BASELINES):
        raise ValueError(f"baseline は {BASELINES} の組が必要です")
    if not math.isfinite(core_margin):
        raise ValueError("core_margin は有限値が必要です")
    deltas: dict[tuple[str, str], float | None] = {}
    reasons: list[str] = []
    for baseline in BASELINES:
        records = records_by_baseline[baseline]
        for record in records:
            if record.bucket not in ZONES:
                raise ValueError(f"bucket は {ZONES} のどれかが必要です")
        for zone in ZONES:
            zone_records = [r for r in records if r.bucket == zone]
            games = len(zone_records)
            if games < thresholds.min_games:
                deltas[(baseline, zone)] = None
                reasons.append(f"{baseline}・{zone} の対局数が足りません（{games} < {thresholds.min_games}）")
                continue
            delta = elo_delta(zone_records)
            deltas[(baseline, zone)] = delta
            if zone == "CORE":
                if delta < core_margin:
                    reasons.append(f"{baseline}・CORE の Elo 差が margin に届きません（{delta} < {core_margin}）")
            elif delta <= 0.0:
                reasons.append(f"{baseline}・{zone} の Elo 差が 0 以下です（{delta}）")
    return SupremacyDecision(passed=not reasons, elo_deltas=deltas, reasons=tuple(reasons))


# JSONL（1 行 1 つの JSON 辞書）を読む。空行は読み飛ばす。
# {
#   "責務": {"load_jsonl": "JSONL の各行を辞書として読む"},
#   "引数": {"path": "読む JSONL のパス"},
#   "戻り値": {"rows": "行ごとの辞書の列（行の順）"},
#   "副作用": ["ファイルを読み取りで開く"],
#   "エラー": {"ValueError": "行が JSON として読めない・辞書でない時（行番号を含む）", "OSError": "ファイルを開けない時"}
# }
def load_jsonl(path: Path) -> list[dict]:
    rows: list[dict] = []
    with Path(path).open(encoding="utf-8") as handle:
        for number, line in enumerate(handle, start=1):
            text = line.strip()
            if not text:
                continue
            try:
                row = json.loads(text)
            except json.JSONDecodeError as exc:
                raise ValueError(f"{path} の {number} 行目が JSON ではありません") from exc
            if not isinstance(row, dict):
                raise ValueError(f"{path} の {number} 行目は辞書が必要です")
            rows.append(row)
    return rows


# 整数の項目を取り出す（bool は整数として受けない）。
# {
#   "責務": {"_int_field": "辞書から整数の項目を取り出し、型を検査する"},
#   "引数": {"row": "検査する辞書", "key": "項目名", "label": "エラー文に使う行の説明"},
#   "戻り値": {"value": "整数の値"},
#   "エラー": {"ValueError": "項目が無い・整数でない時"}
# }
def _int_field(row: Mapping[str, object], key: str, label: str) -> int:
    value = row.get(key)
    if not isinstance(value, int) or isinstance(value, bool):
        raise ValueError(f"{label} の {key} は整数が必要です")
    return value


# games.jsonl の対局と区分の行を結び付け、番犬側の 1 局ずつの記録にする。
# {
#   "責務": {"records_from_league": "対局番号で games と区分を結び付け、BenchmarkRecord の列を作る"},
#   "処理": [
#     "区分の対局番号が重複していないか検査する",
#     "各対局に区分が 1 つあるか検査する（無い対局は落とす）",
#     "区分が対局に無い（余り）なら落とす",
#     "区分の項目（banken_is_a・arm・bucket・fallback_moves・moves）を検査し、record_from_game で記録にする"
#   ],
#   "引数": {
#     "games": "games.jsonl の行（対局番号 game と result を含む辞書）",
#     "annotations": "区分の行（game・banken_is_a・arm・bucket・fallback_moves・moves を含む辞書）"
#   },
#   "戻り値": {"records": "番犬側の 1 局ごとの記録（games の順）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "対局番号の重複・区分の欠け・余り・項目の型や範囲が不正な時"},
#   "補足": ["区分の作り方（対局の走らせ方と fallback の数の集め方）は未実装で、#516 の残件です。前提は #202 の分割 7（USI 化）と #512 の専門モデルの学習済み成果物（main に無い）"]
# }
def records_from_league(games: Sequence[Mapping[str, object]], annotations: Sequence[Mapping[str, object]]) -> list[BenchmarkRecord]:
    by_game: dict[int, Mapping[str, object]] = {}
    for row in annotations:
        number = _int_field(row, "game", "区分")
        if number in by_game:
            raise ValueError(f"区分の対局番号 {number} が重複しています")
        by_game[number] = row
    seen: set[int] = set()
    records: list[BenchmarkRecord] = []
    for game in games:
        number = _int_field(game, "game", "対局")
        if number in seen:
            raise ValueError(f"対局番号 {number} が重複しています")
        seen.add(number)
        row = by_game.get(number)
        if row is None:
            raise ValueError(f"対局番号 {number} の区分がありません")
        banken_is_a = row.get("banken_is_a")
        if not isinstance(banken_is_a, bool):
            raise ValueError(f"区分 {number} の banken_is_a は真偽値が必要です")
        arm = row.get("arm")
        bucket = row.get("bucket")
        if not isinstance(arm, str) or not isinstance(bucket, str):
            raise ValueError(f"区分 {number} の arm と bucket は文字列が必要です")
        records.append(
            record_from_game(
                game,
                banken_is_a=banken_is_a,
                arm=arm,
                bucket=bucket,
                fallback_moves=_int_field(row, "fallback_moves", f"区分 {number}"),
                moves=_int_field(row, "moves", f"区分 {number}"),
            )
        )
    extra = sorted(set(by_game) - seen)
    if extra:
        raise ValueError(f"games に無い区分があります（対局番号 {extra[0]} など）")
    return records


# 専門モデル対 baseline の判定と、baseline ごとの集計を 1 つの辞書にまとめる。
# {
#   "責務": {"benchmark_report": "supremacy_decision と summarize_benchmark の結果を JSON にできる辞書にまとめる"},
#   "処理": ["supremacy_decision で合否を求める", "baseline ごとに summarize_benchmark で集計する", "Elo 差の組を「baseline/領域」の文字列の鍵にする"],
#   "引数": {
#     "records_by_baseline": "baseline 名から、その相手との番犬側の記録の列",
#     "thresholds": "gate の閾値",
#     "core_margin": "CORE で必要な Elo 差"
#   },
#   "戻り値": {"report": "passed・reasons・elo_deltas・summary を持つ辞書"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "supremacy_decision と同じ条件で不正な時"}
# }
def benchmark_report(
    records_by_baseline: Mapping[str, Sequence[BenchmarkRecord]],
    thresholds: GateThresholds,
    core_margin: float = CORE_MARGIN_ELO,
) -> dict[str, object]:
    decision = supremacy_decision(records_by_baseline, thresholds, core_margin)
    return {
        "passed": decision.passed,
        "reasons": list(decision.reasons),
        "elo_deltas": {f"{baseline}/{zone}": delta for (baseline, zone), delta in decision.elo_deltas.items()},
        "summary": {baseline: summarize_benchmark(records_by_baseline[baseline]) for baseline in BASELINES},
    }


# CLI の引数を解析して、2 組の games.jsonl と区分から合否の JSON を出す。
# {
#   "責務": {"main": "通常学習と OpeningProvider-only の比較を読み、gate の合否を JSON で出す"},
#   "処理": [
#     "引数を解析する（各 baseline の games と区分、閾値、core_margin、出力先）",
#     "JSONL を読み、records_from_league で記録にする",
#     "benchmark_report で判定し、JSON を標準出力（または --out）へ書く"
#   ],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "合格 0、不合格 1、入力や引数の誤り 2"},
#   "副作用": ["--out が指定されたら、そのファイルへ JSON を書く"],
#   "エラー": {"ValueError": "入力が不正（終了コード 2 で報告）", "OSError": "ファイルを開けない（終了コード 2 で報告）"}
# }
def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="番犬ヌーヌーの専門モデル対 baseline の比較（#516）")
    for baseline in BASELINES:
        flag = baseline.replace("_", "-")
        parser.add_argument(f"--{flag}-games", dest=f"{baseline}_games", required=True, type=Path)
        parser.add_argument(f"--{flag}-annotations", dest=f"{baseline}_annotations", required=True, type=Path)
    parser.add_argument("--min-games", type=int, default=DEFAULT_MIN_GAMES)
    parser.add_argument("--core-margin", type=float, default=CORE_MARGIN_ELO)
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args(argv)
    try:
        thresholds = GateThresholds(min_games=args.min_games)
        records_by_baseline = {}
        for baseline in BASELINES:
            records_by_baseline[baseline] = records_from_league(
                load_jsonl(getattr(args, f"{baseline}_games")),
                load_jsonl(getattr(args, f"{baseline}_annotations")),
            )
        report = benchmark_report(records_by_baseline, thresholds, args.core_margin)
    except (ValueError, OSError) as exc:
        print(f"入力が不正です: {exc}", file=sys.stderr)
        return 2
    text = json.dumps(report, ensure_ascii=False, indent=2)
    if args.out is not None:
        args.out.write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
