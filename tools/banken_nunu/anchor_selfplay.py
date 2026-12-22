#!/usr/bin/env python3
"""番犬ヌーヌーの anchor-start / deviation self-play の生成計画（標準ライブラリのみ、#202 の分割 3）。

anchor の局面から始める対局と、初期局面から通しで始める対局の件数の配分、分岐ごとの seed、
学習時と評価時の探索の揺らぎ（profile）を決めます。対局の実行（runner への接続）は分割 9 までの後続で行います。
anchor 起点の割合は、リーグ対局の結果から `tune_anchor_ratio` で自動調整できます（数値の自動調整の入口）。
"""

from __future__ import annotations

import hashlib
import json
import math
from collections.abc import Sequence
from dataclasses import dataclass

# anchor 起点の既定の割合。仮の値: #202（リーグ対局で `tune_anchor_ratio` により調整する）。
DEFAULT_ANCHOR_RATIO = 0.7
# 割合の調整の範囲と 1 回の調整幅。仮の値: #202（実測後に定義）。
ANCHOR_RATIO_BOUNDS = (0.3, 0.9)
ANCHOR_RATIO_STEP = 0.05
# seed は 63 ビットの非負整数として扱う（JSON や C++ の符号付き整数で壊れないようにする）。
_SEED_MASK = (1 << 63) - 1


# 学習時の分岐の揺らぎ（探索の profile）。評価時は決定的な profile を使う。
# {
#   "責務": {"BranchProfile": "1 つの分岐の探索の揺らぎ（root 乱数・top-k・分岐の深さ・相手の多様性・seed）を保持する"},
#   "フィールド": {
#     "root_randomization": "根の手の乱数化の強さ（0 以上 1 以下。0 は決定的）",
#     "top_k": "乱数で選ぶ上位の候補数（1 以上。1 は決定的）",
#     "branch_depth": "分岐の深さ（手数。1 以上）",
#     "opponent_diversity": "相手の多様性の強さ（0 以上 1 以下）",
#     "seed": "分岐の乱数 seed（0 以上 2^63 未満）"
#   },
#   "エラー": {"ValueError": "範囲外の値の時"}
# }
@dataclass(frozen=True)
class BranchProfile:
    root_randomization: float
    top_k: int
    branch_depth: int
    opponent_diversity: float
    seed: int

    # {
    #   "責務": {"__post_init__": "profile の各項目が範囲内か検査する"},
    #   "処理": ["割合は 0 以上 1 以下の有限値か検査する", "top_k と branch_depth は 1 以上か検査する", "seed は 0 以上 2^63 未満か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        for name, value in (("root_randomization", self.root_randomization), ("opponent_diversity", self.opponent_diversity)):
            if not (math.isfinite(value) and 0.0 <= value <= 1.0):
                raise ValueError(f"{name} は 0 以上 1 以下の有限値が必要です")
        if self.top_k < 1:
            raise ValueError("top_k は 1 以上が必要です")
        if self.branch_depth < 1:
            raise ValueError("branch_depth は 1 以上が必要です")
        if not (0 <= self.seed <= _SEED_MASK):
            raise ValueError("seed は 0 以上 2^63 未満が必要です")


# 生成の 1 件分の計画。anchor 起点か通しか、対象の anchor、分岐番号、profile を保持する。
# {
#   "責務": {"GenerationJob": "self-play 1 件分の生成条件を保持する"},
#   "フィールド": {
#     "kind": "anchor（anchor の局面から）か full（初期局面から通しで）",
#     "anchor_id": "kind が anchor の時の anchor の識別子。full の時は None",
#     "branch_index": "同じ縄張り内の分岐番号（0 以上）",
#     "profile": "この件の探索の profile（BranchProfile）"
#   }
# }
@dataclass(frozen=True)
class GenerationJob:
    kind: str
    anchor_id: str | None
    branch_index: int
    profile: BranchProfile


# 生成計画の入力。縄張り・anchor・件数・割合・基準 seed・学習時の揺らぎの設定を保持する。
# {
#   "責務": {"AnchorSelfplayConfig": "1 縄張り分の生成計画の入力を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子（空でない）",
#     "anchor_ids": "anchor の識別子の列（anchor 起点の件がある時は 1 つ以上）",
#     "total_games": "生成する self-play の総件数（0 以上）",
#     "anchor_ratio": "anchor 起点の割合（0 以上 1 以下）",
#     "base_seed": "基準 seed（0 以上 2^63 未満）",
#     "root_randomization": "学習時の根の手の乱数化（0 以上 1 以下）",
#     "top_k": "学習時の top-k（1 以上）",
#     "branch_depth": "学習時の分岐の深さ（1 以上）",
#     "opponent_diversity": "学習時の相手の多様性（0 以上 1 以下）"
#   },
#   "エラー": {"ValueError": "範囲外の値・空の識別子の時"}
# }
@dataclass(frozen=True)
class AnchorSelfplayConfig:
    territory_id: str
    anchor_ids: tuple[str, ...]
    total_games: int
    anchor_ratio: float = DEFAULT_ANCHOR_RATIO
    base_seed: int = 0
    root_randomization: float = 0.3  # 仮の値: #202（実測後に定義）
    top_k: int = 3  # 仮の値: #202（実測後に定義）
    branch_depth: int = 4  # 仮の値: #202（実測後に定義）
    opponent_diversity: float = 0.3  # 仮の値: #202（実測後に定義）

    # {
    #   "責務": {"__post_init__": "設定の各項目が範囲内で、縄張りと anchor の識別子が正しいか検査する"},
    #   "処理": ["縄張りの識別子が空でないか検査する", "anchor の識別子が空でないか、重複しないか検査する", "総件数・割合・seed の範囲を検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not self.territory_id:
            raise ValueError("territory_id が空です")
        if any(not anchor_id for anchor_id in self.anchor_ids):
            raise ValueError("anchor_id が空です")
        if len(set(self.anchor_ids)) != len(self.anchor_ids):
            raise ValueError("anchor_id が重複しています")
        if self.total_games < 0:
            raise ValueError("total_games は 0 以上が必要です")
        if not (math.isfinite(self.anchor_ratio) and 0.0 <= self.anchor_ratio <= 1.0):
            raise ValueError("anchor_ratio は 0 以上 1 以下の有限値が必要です")
        if not (0 <= self.base_seed <= _SEED_MASK):
            raise ValueError("base_seed は 0 以上 2^63 未満が必要です")
        # 分岐の profile 自体の範囲は BranchProfile の検査に任せる（ここでは作って確かめる）
        BranchProfile(self.root_randomization, self.top_k, self.branch_depth, self.opponent_diversity, 0)


# anchor 起点と通しの件数を、総件数と割合から決める。
# {
#   "責務": {"split_generation_counts": "総件数を anchor 起点と通しの件数へ配分する"},
#   "処理": ["anchor 起点の件数を 総件数 × 割合 を四捨五入（0.5 は切り上げ）して求める", "残りを通しの件数にする"],
#   "引数": {"total": "総件数（0 以上）", "anchor_ratio": "anchor 起点の割合（0 以上 1 以下）"},
#   "戻り値": {"counts": "（anchor 起点の件数, 通しの件数）の組。合計は total に一致する"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "total が負、または割合が範囲外の時"}
# }
def split_generation_counts(total: int, anchor_ratio: float) -> tuple[int, int]:
    if total < 0:
        raise ValueError("total は 0 以上が必要です")
    if not (math.isfinite(anchor_ratio) and 0.0 <= anchor_ratio <= 1.0):
        raise ValueError("anchor_ratio は 0 以上 1 以下の有限値が必要です")
    anchor_count = math.floor(total * anchor_ratio + 0.5)
    return anchor_count, total - anchor_count


# 分岐の seed を、基準 seed・縄張り・anchor・分岐番号から決める（sha256 で決定的に求める）。
# {
#   "責務": {"derive_branch_seed": "同じ入力なら同じ、入力が違えば別の seed を返す"},
#   "処理": ["基準 seed・縄張り・anchor・分岐番号を JSON の配列にする", "その UTF-8 の sha256 の先頭 8 バイトを 63 ビットへ切り詰める"],
#   "引数": {"base_seed": "基準 seed", "territory_id": "縄張りの識別子", "anchor_id": "anchor の識別子（通しは空文字）", "branch_index": "分岐番号"},
#   "戻り値": {"seed": "0 以上 2^63 未満の seed"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "base_seed または branch_index が範囲外の時"}
# }
def derive_branch_seed(base_seed: int, territory_id: str, anchor_id: str, branch_index: int) -> int:
    if not (0 <= base_seed <= _SEED_MASK):
        raise ValueError("base_seed は 0 以上 2^63 未満が必要です")
    if branch_index < 0:
        raise ValueError("branch_index は 0 以上が必要です")
    payload = json.dumps([base_seed, territory_id, anchor_id, branch_index], ensure_ascii=False, separators=(",", ":"))
    digest = hashlib.sha256(payload.encode("utf-8")).digest()
    return int.from_bytes(digest[:8], "big") & _SEED_MASK


# 生成計画を作る。anchor 起点の件は anchor の列へ順に割り当て、残りは通しにする。
# {
#   "責務": {"build_generation_plan": "縄張り 1 つ分の self-play の生成計画（件ごとの kind・anchor・分岐番号・profile）を作る"},
#   "処理": [
#     "split_generation_counts で anchor 起点と通しの件数を決める",
#     "anchor 起点の件は anchor の列へ循環して割り当て、分岐番号ごとに seed を導出する",
#     "通しの件は初期局面からの分岐として、同様に seed を導出する",
#     "学習時の揺らぎを profile にする"
#   ],
#   "引数": {"config": "生成計画の入力"},
#   "戻り値": {"jobs": "生成の計画の列（anchor 起点の件が先、通しの件が後）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "anchor 起点の件があるのに anchor が 1 つも無い時"}
# }
def build_generation_plan(config: AnchorSelfplayConfig) -> list[GenerationJob]:
    anchor_count, full_count = split_generation_counts(config.total_games, config.anchor_ratio)
    if anchor_count > 0 and not config.anchor_ids:
        raise ValueError("anchor 起点の件があるのに anchor_ids が空です")
    jobs: list[GenerationJob] = []
    for index in range(anchor_count):
        anchor_id = config.anchor_ids[index % len(config.anchor_ids)]
        jobs.append(_make_job("anchor", anchor_id, index, config))
    for index in range(full_count):
        jobs.append(_make_job("full", None, index, config))
    return jobs


# 1 件分の GenerationJob を作る（seed は分岐番号から導出する）。
# {
#   "責務": {"_make_job": "1 件分の計画を、導出した seed と学習時の profile で作る"},
#   "処理": ["anchor の識別子（通しは空文字）と分岐番号から seed を導出する", "学習時の揺らぎを BranchProfile にする"],
#   "引数": {"kind": "anchor か full", "anchor_id": "anchor の識別子または None", "index": "分岐番号", "config": "生成計画の入力"},
#   "戻り値": {"job": "生成の 1 件分の計画"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "profile の値が範囲外の時"}
# }
def _make_job(kind: str, anchor_id: str | None, index: int, config: AnchorSelfplayConfig) -> GenerationJob:
    seed = derive_branch_seed(config.base_seed, config.territory_id, anchor_id or "", index)
    profile = BranchProfile(
        root_randomization=config.root_randomization,
        top_k=config.top_k,
        branch_depth=config.branch_depth,
        opponent_diversity=config.opponent_diversity,
        seed=seed,
    )
    return GenerationJob(kind=kind, anchor_id=anchor_id, branch_index=index, profile=profile)


# 評価時の決定的な profile（揺らぎ無し）を返す。seed は基準の値をそのまま使う。
# {
#   "責務": {"evaluation_profile": "評価時の決定的な探索 profile を返す"},
#   "処理": ["揺らぎを 0 にし、top-k を 1 にする", "seed を引数の値にする"],
#   "引数": {"seed": "評価の seed（0 以上 2^63 未満）"},
#   "戻り値": {"profile": "決定的な BranchProfile"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "seed が範囲外の時"}
# }
def evaluation_profile(seed: int) -> BranchProfile:
    return BranchProfile(root_randomization=0.0, top_k=1, branch_depth=1, opponent_diversity=0.0, seed=seed)


# リーグ対局の結果から anchor 起点の割合を 1 段階だけ調整する。数値の自動調整の入口（#202）。
# {
#   "責務": {"tune_anchor_ratio": "anchor 起点と通しの勝率を比べ、勝率の高い側へ割合を小さく動かす"},
#   "処理": [
#     "両方の対局数が 1 以上なら勝率を比べる（どちらかが 0 なら変えない）",
#     "anchor 起点の勝率が高ければ割合を step だけ増やし、低ければ減らす（同じなら変えない）",
#     "結果を bounds の範囲に収める"
#   ],
#   "引数": {
#     "current": "現在の anchor 起点の割合",
#     "anchor_wins": "anchor 起点の勝ち数", "anchor_games": "anchor 起点の対局数",
#     "full_wins": "通しの勝ち数", "full_games": "通しの対局数",
#     "step": "1 回の調整幅（0 より大きい）", "bounds": "割合の下限と上限の組"
#   },
#   "戻り値": {"ratio": "調整後の anchor 起点の割合"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "勝ち数が負・対局数より多い・step が 0 以下・bounds が不正な時"}
# }
def tune_anchor_ratio(
    current: float,
    anchor_wins: int,
    anchor_games: int,
    full_wins: int,
    full_games: int,
    step: float = ANCHOR_RATIO_STEP,
    bounds: tuple[float, float] = ANCHOR_RATIO_BOUNDS,
) -> float:
    for wins, games in ((anchor_wins, anchor_games), (full_wins, full_games)):
        if games < 0 or wins < 0 or wins > games:
            raise ValueError("勝ち数と対局数が不正です")
    if not (math.isfinite(step) and step > 0.0):
        raise ValueError("step は 0 より大きい有限値が必要です")
    low, high = bounds
    if not (0.0 <= low <= high <= 1.0):
        raise ValueError("bounds は 0 以上 1 以下で下限が上限以下である必要があります")
    if anchor_games == 0 or full_games == 0:
        return min(high, max(low, current))
    anchor_rate = anchor_wins / anchor_games
    full_rate = full_wins / full_games
    if anchor_rate > full_rate:
        moved = current + step
    elif anchor_rate < full_rate:
        moved = current - step
    else:
        moved = current
    return min(high, max(low, moved))


# 生成計画の件数の合計を検査用に数える（テストと報告の共通部品）。
# {
#   "責務": {"count_kinds": "生成計画を kind ごとに件数へ数える"},
#   "引数": {"jobs": "生成計画の列"},
#   "戻り値": {"counts": "kind から件数への対応"},
#   "副作用": ["なし"],
#   "エラー": {"なし": "例外は送出しない"}
# }
def count_kinds(jobs: Sequence[GenerationJob]) -> dict[str, int]:
    counts: dict[str, int] = {}
    for job in jobs:
        counts[job.kind] = counts.get(job.kind, 0) + 1
    return counts
