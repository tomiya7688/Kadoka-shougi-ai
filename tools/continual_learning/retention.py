#!/usr/bin/env python3
"""新世代学習で古い戦略を忘れないための純粋部分。世代ごとの評価値の記録、忘却の検出、過去局面の再生量の計算を行う（Issue #270）。

学習の実行と対局評価への接続は含まない（依存: 学習基盤 / 対局評価）。閾値には既定値を置かず、呼び出し側が必ず指定する。
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from fractions import Fraction
from typing import Tuple


# {
#   "責務": {"GenerationRecord": "1 世代の評価値（勝率）と、その根拠になった局数を表す"},
#   "フィールド": {
#     "generation": "世代番号（0 以上の整数）",
#     "value": "評価値（0 以上 1 以下の Fraction。勝率）",
#     "games": "評価に使った局数（1 以上の整数）"
#   },
#   "エラー": {"TypeError": "整数や Fraction 以外を渡したとき", "ValueError": "範囲外の値を渡したとき"},
#   "補足": ["値は誤差の無い有理数として比較する（adoption_gate と同じ方針）"]
# }
@dataclass(frozen=True)
class GenerationRecord:
    generation: int
    value: Fraction
    games: int

    # {
    #   "責務": {"__post_init__": "生成直後に各フィールドの型と範囲を検査し、値を Fraction に揃える"},
    #   "処理": ["bool と float を拒否する", "世代番号と局数の範囲を検査する", "value を Fraction にして 0 以上 1 以下か検査する"],
    #   "引数": {},
    #   "戻り値": {},
    #   "副作用": ["frozen のため object.__setattr__ で value を正規化する"],
    #   "エラー": {"TypeError": "型が不正なとき", "ValueError": "範囲外のとき"}
    # }
    def __post_init__(self) -> None:
        if not _is_plain_int(self.generation) or self.generation < 0:
            raise ValueError("generation は 0 以上の整数です")
        if not _is_plain_int(self.games) or self.games < 1:
            raise ValueError("games は 1 以上の整数です")
        if isinstance(self.value, bool) or not isinstance(self.value, (int, Fraction)):
            raise TypeError("value は int または Fraction です")
        value = Fraction(self.value)
        if not 0 <= value <= 1:
            raise ValueError("value は 0 以上 1 以下です")
        object.__setattr__(self, "value", value)


# {
#   "責務": {"ForgettingReport": "忘却の判定結果（最新世代・比較の基準・低下量・忘却の有無）を表す"},
#   "フィールド": {
#     "latest": "判定した最新世代の記録",
#     "reference": "比較の基準になった直近の最良の記録",
#     "drop": "低下量（基準の値 − 最新の値。負なら改善）",
#     "forgotten": "低下量が許容量を超えたか"
#   }
# }
@dataclass(frozen=True)
class ForgettingReport:
    latest: GenerationRecord
    reference: GenerationRecord
    drop: Fraction
    forgotten: bool


# {
#   "責務": {"ReplayPlan": "再生の計算結果（忘却の判定・再生割合・追加する局面数）を表す"},
#   "フィールド": {
#     "report": "忘却の判定結果",
#     "share": "学習データ全体に占める過去局面の割合（0 以上 max_share 以下の Fraction）",
#     "replay_rows": "新しい行数に対して追加する過去局面の行数（0 以上の整数）"
#   }
# }
@dataclass(frozen=True)
class ReplayPlan:
    report: ForgettingReport
    share: Fraction
    replay_rows: int


# {
#   "責務": {"_is_plain_int": "bool を除いた整数かを判定する"},
#   "処理": ["bool は整数として扱わない", "int 型かを返す"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"is_int": "bool を除いた int なら True"}
# }
def _is_plain_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"append_record": "世代記録の列の末尾に、より新しい世代の記録を追加する"},
#   "処理": ["末尾より新しい世代番号か検査する", "新しい列（タプル）を返す"],
#   "引数": {"history": "既存の世代記録（世代番号の昇順）", "record": "追加する記録"},
#   "戻り値": {"history": "追加後の世代記録"},
#   "エラー": {"ValueError": "世代番号が末尾以下のとき（重複・逆行を防ぐ）"},
#   "補足": ["入力の列は変更しない（タプルを新しく作る）"]
# }
def append_record(history: Tuple[GenerationRecord, ...], record: GenerationRecord) -> Tuple[GenerationRecord, ...]:
    if history and record.generation <= history[-1].generation:
        raise ValueError("世代番号は既存の最新より大きい必要があります")
    return history + (record,)


# {
#   "責務": {"best_reference": "最新世代の直前 window 世代のうち、最も良い記録を比較の基準として選ぶ"},
#   "処理": ["window が 1 以上の整数か検査する", "記録が 2 件以上あるか検査する", "最新を除く直近 window 件から最大の value を選ぶ", "同点は新しい世代を選ぶ"],
#   "引数": {"history": "世代記録（世代番号の昇順）", "window": "比較に使う直近の世代数（1 以上）"},
#   "戻り値": {"reference": "直近の最良の記録"},
#   "エラー": {"ValueError": "window が不正、または比較対象の世代が無いとき"}
# }
def best_reference(history: Tuple[GenerationRecord, ...], window: int) -> GenerationRecord:
    if not _is_plain_int(window) or window < 1:
        raise ValueError("window は 1 以上の整数です")
    if len(history) < 2:
        raise ValueError("比較する過去世代がありません（記録が 2 件以上必要です）")
    start = max(0, len(history) - 1 - window)
    prior = history[start:-1]
    return max(prior, key=lambda record: (record.value, record.generation))


# {
#   "責務": {"detect_forgetting": "最新世代の値が直近の最良からどれだけ下がったかを求め、許容量を超えたかを判定する"},
#   "処理": ["tolerance が 0 以上か検査する", "直近の最良を選ぶ", "低下量（基準 − 最新）を求める", "低下量が tolerance を超えたら忘却とする"],
#   "引数": {
#     "history": "世代記録（世代番号の昇順）",
#     "window": "比較に使う直近の世代数（1 以上）",
#     "tolerance": "許容する低下量（0 以上。これを超えたら忘却）"
#   },
#   "戻り値": {"report": "忘却の判定結果"},
#   "エラー": {"ValueError": "tolerance が負、window が不正、または比較対象の世代が無いとき", "TypeError": "tolerance が int や Fraction 以外のとき"},
#   "補足": ["低下量が tolerance と同じ値のときは忘却にしない（境界は許容側）"]
# }
def detect_forgetting(history: Tuple[GenerationRecord, ...], window: int, tolerance: Fraction) -> ForgettingReport:
    tolerance = _as_fraction(tolerance, "tolerance")
    if tolerance < 0:
        raise ValueError("tolerance は 0 以上です")
    reference = best_reference(history, window)
    latest = history[-1]
    drop = reference.value - latest.value
    return ForgettingReport(latest=latest, reference=reference, drop=drop, forgotten=drop > tolerance)


# {
#   "責務": {"_as_fraction": "int または Fraction の値を Fraction にする（bool・float は拒否する）"},
#   "処理": ["bool と float を拒否する", "Fraction にして返す"],
#   "引数": {"value": "変換する値", "name": "エラー文に出す引数名"},
#   "戻り値": {"value": "Fraction の値"},
#   "エラー": {"TypeError": "int や Fraction 以外のとき"}
# }
def _as_fraction(value: object, name: str) -> Fraction:
    if isinstance(value, bool) or not isinstance(value, (int, Fraction)):
        raise TypeError(f"{name} は int または Fraction です")
    return Fraction(value)


# {
#   "責務": {"replay_share": "低下量に応じて、学習データ全体に占める過去局面の割合を求める"},
#   "処理": ["引数の関係（tolerance 以上、saturation_drop が tolerance より大きい、max_share が 0 以上 1 未満）を検査する", "低下量が tolerance 以下なら 0 にする", "超過分を saturation_drop までの範囲で 0 から 1 に比例させ、max_share を掛ける"],
#   "引数": {
#     "drop": "低下量（負なら改善）",
#     "tolerance": "許容する低下量（0 以上）",
#     "saturation_drop": "この低下量以上で割合が max_share に達する値（tolerance より大きい）",
#     "max_share": "過去局面の割合の上限（0 以上 1 未満）"
#   },
#   "戻り値": {"share": "過去局面の割合（0 以上 max_share 以下）"},
#   "エラー": {"ValueError": "引数の関係が不正なとき", "TypeError": "int や Fraction 以外のとき"},
#   "補足": ["max_share を 1 未満にするのは、割合から追加行数を求める式（replay_row_count）が 1 で発散するため"]
# }
def replay_share(drop: Fraction, tolerance: Fraction, saturation_drop: Fraction, max_share: Fraction) -> Fraction:
    drop = _as_fraction(drop, "drop")
    tolerance = _as_fraction(tolerance, "tolerance")
    saturation_drop = _as_fraction(saturation_drop, "saturation_drop")
    max_share = _as_fraction(max_share, "max_share")
    if tolerance < 0:
        raise ValueError("tolerance は 0 以上です")
    if saturation_drop <= tolerance:
        raise ValueError("saturation_drop は tolerance より大きい必要があります")
    if not 0 <= max_share < 1:
        raise ValueError("max_share は 0 以上 1 未満です")
    if drop <= tolerance:
        return Fraction(0)
    ratio = min(Fraction(1), (drop - tolerance) / (saturation_drop - tolerance))
    return max_share * ratio


# {
#   "責務": {"replay_row_count": "新しい行数に対して、過去局面の割合になるように追加する行数を求める"},
#   "処理": ["new_rows が 0 以上の整数か検査する", "share が 0 以上 1 未満か検査する", "new_rows × share ÷ (1 − share) を切り捨てる"],
#   "引数": {"new_rows": "新しく学習に入れる行数（0 以上）", "share": "学習データ全体に占める過去局面の割合（0 以上 1 未満）"},
#   "戻り値": {"replay_rows": "追加する過去局面の行数"},
#   "エラー": {"ValueError": "new_rows や share が範囲外のとき", "TypeError": "int や Fraction 以外のとき"},
#   "補足": ["切り捨てるので、追加後の割合は share をわずかに下回ることがある（誤差の無い有理数で計算する）"]
# }
def replay_row_count(new_rows: int, share: Fraction) -> int:
    if not _is_plain_int(new_rows) or new_rows < 0:
        raise ValueError("new_rows は 0 以上の整数です")
    share = _as_fraction(share, "share")
    if not 0 <= share < 1:
        raise ValueError("share は 0 以上 1 未満です")
    return math.floor(Fraction(new_rows) * share / (1 - share))


# {
#   "責務": {"plan_replay": "世代記録から忘却を判定し、再生の割合と追加行数までを一度に求める"},
#   "処理": ["detect_forgetting で低下量を求める", "replay_share で割合を求める", "replay_row_count で追加行数を求める"],
#   "引数": {
#     "history": "世代記録（世代番号の昇順）",
#     "window": "比較に使う直近の世代数（1 以上）",
#     "tolerance": "許容する低下量（0 以上）",
#     "saturation_drop": "割合が max_share に達する低下量（tolerance より大きい）",
#     "max_share": "過去局面の割合の上限（0 以上 1 未満）",
#     "new_rows": "新しく学習に入れる行数（0 以上）"
#   },
#   "戻り値": {"plan": "再生の計算結果"},
#   "エラー": {"ValueError": "各引数の範囲が不正、または比較対象の世代が無いとき", "TypeError": "型が不正なとき"}
# }
def plan_replay(
    history: Tuple[GenerationRecord, ...],
    window: int,
    tolerance: Fraction,
    saturation_drop: Fraction,
    max_share: Fraction,
    new_rows: int,
) -> ReplayPlan:
    report = detect_forgetting(history, window, tolerance)
    share = replay_share(report.drop, tolerance, saturation_drop, max_share)
    return ReplayPlan(report=report, share=share, replay_rows=replay_row_count(new_rows, share))
