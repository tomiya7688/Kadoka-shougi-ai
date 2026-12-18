#!/usr/bin/env python3
"""anchor-start 学習の生成計画を作る。対局の実行は既存の対局 runner へ caller が渡す。

anchor の局面から始める生成と、初期局面から通しで始める生成を、割合どおりに割り当てます（#202 の分割 3）。
"""

from __future__ import annotations

from typing import Mapping, Sequence

from banken_nunu_territory import (
    OpeningTerritory,
    config_hash,
    derive_branch_seed,
    is_route_prefix,
    split_generation_counts,
)

# 学習時の分岐の探索揺らぎの既定。仮の値は Issue 番号を同じ行に書く（#202）。
# {
#   "責務": {"DEFAULT_TRAINING_PROFILE": "学習時の分岐の揺らぎの既定値を持つ"},
#   "補足": ["評価時は決定的な profile を使い、この値は使わない"]
# }
DEFAULT_TRAINING_PROFILE: dict[str, object] = {
    "sampling": "top_k",
    "top_k": 3,  # 仮の値: #202（実測後に定義）
    "root_randomization": True,
    "branch_depth_max": 6,  # 仮の値: #202（実測後に定義）
}

# 評価時の決定的な profile。
EVAL_PROFILE: dict[str, object] = {"sampling": "deterministic", "top_k": 1}


# 1 件の生成ジョブ（anchor 起点または初期局面起点、学習時の揺らぎ、seed を持つ）を作る。
# {
#   "責務": {"build_generation_plan": "縄張りの anchor と初期局面から、割合どおりの生成ジョブ列を作る"},
#   "処理": [
#     "生成件数を anchor 起点と初期局面起点に割る",
#     "anchor 起点のジョブは anchor を順に巡回して割り当てる",
#     "初期局面起点のジョブは開始経路を空にする",
#     "各ジョブに決定的な seed と設定の hash を付ける"
#   ],
#   "引数": {
#     "territory": "縄張りの定義",
#     "base_seed": "基準の seed",
#     "total_games": "生成する総数（0 以上）",
#     "anchor_start_percent": "anchor 起点の割合（%）",
#     "training_profile": "学習時の揺らぎの設定（省略時は既定）"
#   },
#   "戻り値": {"jobs": "生成ジョブの辞書の列"},
#   "エラー": {"ValueError": "件数や割合が不正な時（split_generation_counts と同じ）"},
#   "補足": ["同じ入力には同じジョブ列を返す"]
# }
def build_generation_plan(
    territory: OpeningTerritory,
    base_seed: int,
    total_games: int,
    anchor_start_percent: int = 70,  # 仮の値: #202（実測後に定義）
    training_profile: Mapping[str, object] | None = None,
) -> list[dict[str, object]]:
    profile = dict(training_profile or DEFAULT_TRAINING_PROFILE)
    anchor_count, full_count = split_generation_counts(total_games, anchor_start_percent)
    anchors = territory.anchor_positions
    jobs: list[dict[str, object]] = []
    # anchor 起点のジョブ
    for index in range(anchor_count):
        anchor = anchors[index % len(anchors)]
        seed = derive_branch_seed(base_seed, territory.territory_id, anchor, index)
        jobs.append(_job("anchor_start", territory, anchor, index, seed, profile))
    # 初期局面起点のジョブ（一定割合は経路の走査を含めるため）
    for index in range(full_count):
        seed = derive_branch_seed(base_seed, territory.territory_id, "startpos", index)
        jobs.append(_job("full_game", territory, "startpos", index, seed, profile))
    return jobs


# 1 件のジョブの辞書を作る。
# {
#   "責務": {"_job": "生成ジョブ 1 件の辞書を作る"},
#   "処理": ["設定を辞書にまとめる", "設定の hash を付ける"],
#   "引数": {
#     "mode": "anchor_start または full_game",
#     "territory": "縄張りの定義",
#     "start_id": "開始局面の識別子（anchor または startpos）",
#     "index": "ジョブの番号",
#     "seed": "決定的な seed",
#     "profile": "学習時の揺らぎの設定"
#   },
#   "戻り値": {"job": "ジョブの辞書"}
# }
def _job(mode: str, territory: OpeningTerritory, start_id: str, index: int, seed: int, profile: Mapping[str, object]) -> dict[str, object]:
    settings = {
        "mode": mode,
        "territory_id": territory.territory_id,
        "start_id": start_id,
        "seed": seed,
        "profile": dict(profile),
        "eval_profile": dict(EVAL_PROFILE),
    }
    return {"index": index, **settings, "config_hash": config_hash(settings)}


# 生成ジョブを、対局 runner（tools/usi_match の run_match の openings）へ渡せる開始局面の列にする（#202 の分割 3 の接続点）。
# {
#   "責務": {"openings_for_runner": "生成計画の各ジョブを、ペアごとの開始局面（startpos からの USI 指し手列）にする"},
#   "処理": [
#     "anchor 起点のジョブは、anchor へ至る経路を anchor_routes から引く",
#     "経路が縄張りの正規経路または許す変化の接頭辞か確かめる",
#     "初期局面起点のジョブは None にし、runner に自分で開始局面を作らせる"
#   ],
#   "引数": {
#     "jobs": "build_generation_plan の戻り値",
#     "territory": "縄張りの定義",
#     "anchor_routes": "anchor の識別子から、startpos からの USI 指し手列（tuple）への対応"
#   },
#   "戻り値": {"openings": "ジョブの順の列。各要素は指し手列か None"},
#   "エラー": {"ValueError": "anchor の経路が無い、縄張りの経路に合わない、モードが不明な時"},
#   "補足": ["経路が anchor に実際に到達するかは確かめない（局面の走査は行わない。未検証の入力として caller が保証する）"]
# }
def openings_for_runner(
    jobs: Sequence[Mapping[str, object]],
    territory: OpeningTerritory,
    anchor_routes: Mapping[str, Sequence[str]],
) -> list[list[str] | None]:
    openings: list[list[str] | None] = []
    for job in jobs:
        mode = job["mode"]
        if mode == "anchor_start":
            anchor = str(job["start_id"])
            if anchor not in anchor_routes:
                raise ValueError(f"anchor の経路がありません: {anchor}")
            route = tuple(anchor_routes[anchor])
            if not is_route_prefix(territory, route):
                raise ValueError(f"anchor の経路が縄張りの経路に合いません: {anchor}")
            openings.append(list(route))
        elif mode == "full_game":
            openings.append(None)
        else:
            raise ValueError(f"生成ジョブのモードが不明です: {mode}")
    return openings
