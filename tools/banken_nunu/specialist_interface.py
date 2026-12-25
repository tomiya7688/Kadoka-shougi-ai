#!/usr/bin/env python3
"""番犬ヌーヌーの SpecialistModel の共通 I/F と NN 学習の計画値（標準ライブラリのみ、torch を import しない）。

v1 の軽量モデル（specialist.py）と NN の専門モデルを、同じ fit / select_move / to_dict で差し替えるための口です。
実装本体は含みません。NN の実装は依存（#512 の分割 5 の NN 部品のマージ）が済んでから接続します。
局面と着手は不透明な文字列として扱い、将棋の合法手生成には依存しません。
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Mapping, Protocol, Sequence, runtime_checkable


# SpecialistModel の共通 I/F。軽量モデルと NN のどちらも同じ呼び出しで学習・推論できるようにする。
# {
#   "責務": {"SpecialistModel": "専門モデルが満たす fit / select_move / to_dict の契約を表す"},
#   "処理": ["fit で局面と着手の学習サンプルを受け取る", "select_move で合法手の中から着手を選ぶ", "to_dict で保存用の値にする"],
#   "補足": ["runtime_checkable のため isinstance で契約の有無だけを確かめられる", "未学習の場合 select_move は None を返す"]
# }
@runtime_checkable
class SpecialistModel(Protocol):
    # {
    #   "責務": {"fit": "学習サンプルからモデルを学習する"},
    #   "引数": {"samples": "局面識別子と着手の組の列（不透明な文字列）"},
    #   "戻り値": "None",
    #   "副作用": "モデルの内部状態を更新する"
    # }
    def fit(self, samples: Sequence[tuple[str, str]]) -> None: ...

    # {
    #   "責務": {"select_move": "局面で合法手の中から最も適した着手を選ぶ"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の一覧（不透明な文字列）"},
    #   "戻り値": "選んだ着手。学習していない、または該当が無い場合は None"
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None: ...

    # {
    #   "責務": {"to_dict": "保存用の辞書を返す"},
    #   "戻り値": "JSON に変換できる辞書。学習していない場合は None"
    # }
    def to_dict(self) -> dict | None: ...


# NN 学習の計画値。学習データの規模と学習環境の既定値を 1 か所に集める。
# {
#   "責務": {"SpecialistTrainingPlan": "NN 学習の規模と環境の既定値を表す（実行はしない）"},
#   "フィールド": {
#     "max_samples": "学習サンプルの上限件数（仮の値（#512））",
#     "device": "学習に使う環境。既定は gpu（GPU が無い時は呼び出し側が CPU へ落とす）",
#     "max_parallel_jobs": "同時に実行する学習の件数。既定は 1（1 件ずつ順に実行）"
#   },
#   "補足": ["本文に根拠の無い値のため、すべて仮の値（#512）", "長時間の学習はこの値の定義だけでは行わない"]
# }
@dataclass(frozen=True)
class SpecialistTrainingPlan:
    max_samples: int = 100000  # 仮の値（#512）
    device: str = "gpu"  # 仮の値（#512）
    max_parallel_jobs: int = 1  # 仮の値（#512）

    # {
    #   "責務": {"__post_init__": "計画値の範囲を検査する"},
    #   "処理": ["max_samples と max_parallel_jobs が 1 以上か確かめる", "device が gpu か cpu かを確かめる"],
    #   "エラー": "範囲外の値は ValueError を送出する"
    # }
    def __post_init__(self) -> None:
        if self.max_samples < 1:
            raise ValueError("max_samples は 1 以上にしてください")
        if self.max_parallel_jobs < 1:
            raise ValueError("max_parallel_jobs は 1 以上にしてください")
        if self.device not in ("gpu", "cpu"):
            raise ValueError("device は gpu か cpu にしてください")


# 専門モデルが共通 I/F を満たすかを確かめる。
# {
#   "責務": {"check_specialist": "渡されたモデルが SpecialistModel の契約を満たすかを確かめる"},
#   "処理": ["fit / select_move / to_dict の 3 つの呼び出し口があるかを確かめる"],
#   "引数": {"model": "確かめるモデル"},
#   "戻り値": "契約を満たす場合 True、満たさない場合 False"
# }
def check_specialist(model: object) -> bool:
    return isinstance(model, SpecialistModel)


# 学習サンプルの件数が計画の上限を超えないかを確かめる。
# {
#   "責務": {"check_sample_count": "学習サンプルの件数が計画の max_samples 以内かを確かめる"},
#   "処理": ["件数と上限を比べる"],
#   "引数": {"count": "学習サンプルの件数", "plan": "学習の計画値"},
#   "戻り値": "上限以内なら True",
#   "エラー": "件数が負の場合は ValueError を送出する"
# }
def check_sample_count(count: int, plan: SpecialistTrainingPlan) -> bool:
    if count < 0:
        raise ValueError("count は 0 以上にしてください")
    return count <= plan.max_samples


# 局面ごとの着手の出現回数を数える共通の補助（軽量モデルと NN の入力の確かめに使う）。
# {
#   "責務": {"count_samples": "学習サンプルの局面ごとの件数を数える"},
#   "処理": ["局面識別子ごとに出現回数を足す"],
#   "引数": {"samples": "局面識別子と着手の組の列"},
#   "戻り値": "局面識別子から件数への対応"
# }
def count_samples(samples: Sequence[tuple[str, str]]) -> Mapping[str, int]:
    counts: dict[str, int] = {}
    for position_id, _move in samples:
        counts[position_id] = counts.get(position_id, 0) + 1
    return counts
