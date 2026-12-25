#!/usr/bin/env python3
"""番犬ヌーヌーの anchor-start / deviation self-play の生成計画（標準ライブラリのみ、#202 の分割 3）。

anchor の局面から始める対局と、初期局面から通しで始める対局の件数の配分、分岐ごとの seed、
学習時の探索の揺らぎ（usi_match の FluctuationProfile を共有する）を決めます。
対局 runner へは `openings_for_runner` で、ペアごとの開始局面の手列（USI）の列にして渡します。
割合・揺らぎの top-k・branch depth は呼び出し側で指定し、この部品は既定値を持ちません（#202）。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import sys
from collections.abc import Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

# 揺らぎの設定は対局 runner と共有する（二重定義を避けるため。#510 の FluctuationProfile を使う）
_USI_DIR = Path(__file__).resolve().parents[1] / "usi_match"
if str(_USI_DIR) not in sys.path:
    sys.path.insert(0, str(_USI_DIR))
from branch_fluctuation import FluctuationProfile  # noqa: E402

# seed は 63 ビットの非負整数として扱う（JSON や C++ の符号付き整数で壊れないようにする）
_SEED_MASK = (1 << 63) - 1


# 生成計画の 1 件分。anchor 起点か通しか、対象の anchor、分岐番号、seed、学習時の揺らぎを保持する。
# {
#   "責務": {"GenerationJob": "self-play 1 件分の生成条件を保持する"},
#   "フィールド": {
#     "kind": "anchor（anchor の局面から）か full（初期局面から通しで）",
#     "anchor_id": "kind が anchor の時の anchor の識別子。full の時は None",
#     "branch_index": "同じ縄張り内の分岐番号（0 以上）",
#     "seed": "この件の分岐の seed（0 以上 2^63 未満）",
#     "fluctuation": "この件の学習時の揺らぎ（FluctuationProfile）"
#   },
#   "補足": ["seed と fluctuation は runner の match.seed・match.fluctuation へ呼び出し側が写す（#202）"]
# }
@dataclass(frozen=True)
class GenerationJob:
    kind: str
    anchor_id: str | None
    branch_index: int
    seed: int
    fluctuation: FluctuationProfile


# 生成計画の入力。縄張り・anchor・件数・割合・基準 seed・学習時の揺らぎを保持する。
# {
#   "責務": {"AnchorSelfplayConfig": "1 縄張り分の生成計画の入力を保持する"},
#   "フィールド": {
#     "territory_id": "縄張りの識別子（空でない）",
#     "anchor_ids": "anchor の識別子の列（anchor 起点の件がある時は 1 つ以上）",
#     "total_games": "生成する self-play の総件数（0 以上。対局 runner では match.games / 2 と一致させる）",
#     "anchor_ratio": "anchor 起点の割合（0 以上 1 以下。呼び出し側が指定する）",
#     "base_seed": "基準 seed（0 以上 2^63 未満）",
#     "fluctuation": "学習時の揺らぎの設定（FluctuationProfile。top-k・branch depth は呼び出し側が指定する）"
#   },
#   "エラー": {"ValueError": "範囲外の値・空の識別子・重複する anchor の時"}
# }
@dataclass(frozen=True)
class AnchorSelfplayConfig:
    territory_id: str
    anchor_ids: tuple[str, ...]
    total_games: int
    anchor_ratio: float
    base_seed: int
    fluctuation: FluctuationProfile

    # {
    #   "責務": {"__post_init__": "設定の各項目が範囲内で、縄張りと anchor の識別子が正しいか検査する"},
    #   "処理": ["縄張りの識別子が空でないか検査する", "anchor の識別子が空でない・重複しないか検査する", "総件数・割合・seed の範囲を検査する"],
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
        if not isinstance(self.fluctuation, FluctuationProfile):
            raise ValueError("fluctuation は FluctuationProfile が必要です")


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


# 1 件分の GenerationJob を作る（seed は分岐番号から導出する）。
# {
#   "責務": {"_make_job": "1 件分の計画を、導出した seed と学習時の揺らぎで作る"},
#   "処理": ["anchor の識別子（通しは空文字）と分岐番号から seed を導出する", "設定の揺らぎをそのまま持たせる"],
#   "引数": {"kind": "anchor か full", "anchor_id": "anchor の識別子または None", "index": "分岐番号", "config": "生成計画の入力"},
#   "戻り値": {"job": "生成の 1 件分の計画"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "seed の導出の入力が範囲外の時"}
# }
def _make_job(kind: str, anchor_id: str | None, index: int, config: AnchorSelfplayConfig) -> GenerationJob:
    seed = derive_branch_seed(config.base_seed, config.territory_id, anchor_id or "", index)
    return GenerationJob(kind=kind, anchor_id=anchor_id, branch_index=index, seed=seed, fluctuation=config.fluctuation)


# 生成計画を作る。anchor 起点の件は anchor の列へ順に割り当て、残りは通しにする。
# {
#   "責務": {"build_generation_plan": "縄張り 1 つ分の self-play の生成計画（件ごとの kind・anchor・分岐番号・seed・揺らぎ）を作る"},
#   "処理": [
#     "split_generation_counts で anchor 起点と通しの件数を決める",
#     "anchor 起点の件は anchor の列へ循環して割り当て、分岐番号ごとに seed を導出する",
#     "通しの件は初期局面からの分岐として、同様に seed を導出する"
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


# 生成計画の各件を、対局 runner の開始局面（ペアごとの USI の手列）に変換する。
# {
#   "責務": {"openings_for_runner": "生成計画の件ごとに開始局面の手列を対応させ、run_match の openings の形にする"},
#   "処理": [
#     "anchor 起点の件は、その anchor の経路（startpos からの USI の手の列）を使う",
#     "通しの件は空の手列（初期局面から始める）にする",
#     "件の順序を保ったまま、件数と同じ長さの列を返す"
#   ],
#   "引数": {
#     "jobs": "build_generation_plan の戻り値（1 件 = 1 ペア）",
#     "anchor_routes": "anchor の識別子から、startpos からの USI の手の列への対応"
#   },
#   "戻り値": {"openings": "ペアごとの開始局面の手列の列"},
#   "副作用": ["なし"],
#   "補足": ["経路の到達性は検査しない（caller の責務。#202）"],
#   "エラー": {"ValueError": "anchor の経路が無い・手が文字列でない・未知の kind の時"}
# }
def openings_for_runner(jobs: Sequence[GenerationJob], anchor_routes: Mapping[str, Sequence[str]]) -> list[list[str]]:
    openings: list[list[str]] = []
    for job in jobs:
        if job.kind == "full":
            openings.append([])
        elif job.kind == "anchor":
            if job.anchor_id not in anchor_routes:
                raise ValueError(f"anchor_id {job.anchor_id!r} の経路がありません")
            route = list(anchor_routes[job.anchor_id])
            if not all(isinstance(move, str) and move for move in route):
                raise ValueError(f"anchor_id {job.anchor_id!r} の経路は USI の手（空でない文字列）の列にしてください")
            openings.append(route)
        else:
            raise ValueError(f"未知の kind です: {job.kind!r}")
    return openings


# 評価時の決定的な揺らぎ（揺らぎ無し）を返す。評価の seed は runner の match.seed をそのまま使う。
# {
#   "責務": {"evaluation_profile": "評価時の決定的な探索の揺らぎ（揺らぎ無し）を返す"},
#   "処理": ["root_randomization を 0 にし、top_k を 1 にし、branch_depth を 0 にする（揺らぎ無し）"],
#   "引数": {},
#   "戻り値": {"profile": "決定的な FluctuationProfile"},
#   "副作用": ["なし"],
#   "エラー": {"なし": "例外は送出しない"}
# }
def evaluation_profile() -> FluctuationProfile:
    return FluctuationProfile(root_randomization=0.0, top_k=1, branch_depth=0)


# リーグ対局の結果から anchor 起点の割合を 1 段階だけ調整する。数値の自動調整の入口（#202）。
# {
#   "責務": {"tune_anchor_ratio": "anchor 起点と通しの勝率を比べ、勝率の高い側へ割合を step だけ動かす"},
#   "処理": [
#     "両方の対局数が 1 以上なら勝率を比べる（どちらかが 0 なら変えない）",
#     "anchor 起点の勝率が高ければ割合を step だけ増やし、低ければ減らす（同じなら変えない）",
#     "結果を bounds の範囲に収める"
#   ],
#   "引数": {
#     "current": "現在の anchor 起点の割合",
#     "anchor_wins": "anchor 起点の勝ち数", "anchor_games": "anchor 起点の対局数",
#     "full_wins": "通しの勝ち数", "full_games": "通しの対局数",
#     "step": "1 回の調整幅（0 より大きい。呼び出し側が指定する。#202）",
#     "bounds": "割合の下限と上限の組（呼び出し側が指定する。#202）"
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
    step: float,
    bounds: tuple[float, float],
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


# 生成計画の件数を kind ごとに数える（テストと報告の共通部品）。
# {
#   "責務": {"count_kinds": "生成計画を kind ごとの件数へ数える"},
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


# 生成計画の JSON の辞書から、生成計画の入力と anchor の経路を作る（CLI 用）。
# {
#   "責務": {"load_plan": "JSON の辞書を生成計画の入力と anchor の経路に変換する"},
#   "処理": ["必要な項目がそろい、未知の項目が無いか確かめる", "fluctuation を FluctuationProfile.from_dict で作る", "AnchorSelfplayConfig を作る"],
#   "引数": {"data": "生成計画の JSON を読んだ辞書"},
#   "戻り値": {"config": "生成計画の入力", "anchor_routes": "anchor の識別子から手の列への対応"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "辞書でない・項目の不足や未知・値が範囲外の時"}
# }
def load_plan(data) -> tuple[AnchorSelfplayConfig, dict[str, list[str]]]:
    keys = ("territory_id", "anchor_ids", "total_games", "anchor_ratio", "base_seed", "fluctuation", "anchor_routes")
    if not isinstance(data, dict):
        raise ValueError("生成計画はオブジェクトにしてください")
    unknown = set(data) - set(keys)
    if unknown:
        raise ValueError(f"生成計画に未知の項目があります: {sorted(unknown)}")
    missing = [k for k in keys if k not in data]
    if missing:
        raise ValueError(f"生成計画の項目が不足しています: {missing}")
    config = AnchorSelfplayConfig(
        territory_id=data["territory_id"],
        anchor_ids=tuple(data["anchor_ids"]),
        total_games=data["total_games"],
        anchor_ratio=data["anchor_ratio"],
        base_seed=data["base_seed"],
        fluctuation=FluctuationProfile.from_dict(data["fluctuation"]),
    )
    if not isinstance(data["anchor_routes"], dict):
        raise ValueError("anchor_routes はオブジェクトにしてください")
    return config, data["anchor_routes"]


# {
#   "責務": {"main": "生成計画の JSON から、対局 runner の --openings に渡す開始局面の列の JSON を書く"},
#   "処理": ["引数を解析する", "生成計画の JSON を読んで検査する", "計画を作り、開始局面の列を作る", "出力先へ JSON として書く"],
#   "引数": {"argv": "コマンドライン引数（None なら sys.argv）"},
#   "戻り値": {"code": "0 成功 / 1 入力の不備"}
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="番犬ヌーヌーの生成計画から対局 runner 用の開始局面の列を作る")
    parser.add_argument("--plan", required=True, help="生成計画の JSON のパス")
    parser.add_argument("--out", required=True, help="開始局面の列（JSON）の出力先")
    args = parser.parse_args(argv)
    try:
        with open(args.plan, encoding="utf-8") as fp:
            config, routes = load_plan(json.load(fp))
        openings = openings_for_runner(build_generation_plan(config), routes)
    except (OSError, ValueError) as exc:
        print(f"エラー: {exc}", file=sys.stderr)
        return 1
    with open(args.out, "w", encoding="utf-8") as fp:
        json.dump(openings, fp, ensure_ascii=False)
    return 0


if __name__ == "__main__":
    sys.exit(main())
