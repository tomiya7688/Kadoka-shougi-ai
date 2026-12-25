#!/usr/bin/env python3
"""おばけ かどかの完了条件 22（まるに僅かに勝ち越す）の再判定の純粋部分。

仕様の正本は doc/ai/OBAKE_KADOKA_COMPLETION22_V1.md（Issue #519）。
対局の実行や Kadoka Player は含まない。標準ライブラリと usi_match の Wilson 区間だけで動く。
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "usi_match"))
import usi_match  # noqa: E402

# 判定の基準。決着の勝率の 95% Wilson 下限がこの値を超えると合格（Issue #216 由来、変えない）
PASS_LOWER_THRESHOLD = 0.5
# 「僅か・圧倒しない」の下限。調整の決着勝率がこの値を超える必要がある（Issue #519。判定の基準と同じ値）
BAND_LOWER = 0.5
# 「僅か・圧倒しない」の上限。調整の決着勝率がこの値以下である必要がある（Issue #519 で決めた値。2026-12-22 の調整で使った値のため変えない）
BAND_UPPER = 0.65
# 候補選択の基準点。範囲の中央（0.5 と 0.65 の中点）に最も近い候補を選ぶ（事前登録の選択規則。Issue #519）
BAND_CENTER = 0.575
# 基点どうしの最小の間隔。1 回の測定の局数と同じ 200 局（Issue #519。隣の基点と seed が重なるのを防ぐ）
SEED_SPACING_GAMES = 200


# {
#   "責務": {"decisive_rate": "決着局だけで勝率を求める"},
#   "処理": ["勝ちと負けの和が 0 なら None を返す", "勝ちを勝ちと負けの和で割る"],
#   "引数": {"wins": "勝ち数", "losses": "負け数（引き分けは含めない）"},
#   "戻り値": {"rate": "決着の勝率。決着が無ければ None"}
# }
def decisive_rate(wins, losses):
    total = wins + losses
    if total <= 0:
        return None
    return wins / total


# {
#   "責務": {"in_moderate_band": "調整の決着勝率が「僅か・圧倒しない」の範囲にあるかを判定する"},
#   "処理": ["勝率が無ければ False", "下限より大きく上限以下なら True", "それ以外は False"],
#   "引数": {"rate": "決着の勝率（None を含む）"},
#   "戻り値": {"in_band": "範囲に入るなら True"}
# }
def in_moderate_band(rate):
    if rate is None:
        return False
    return BAND_LOWER < rate <= BAND_UPPER


# {
#   "責務": {"select_candidate": "調整の結果から範囲内の候補を1つ選ぶ"},
#   "処理": ["決着の勝率が範囲内の候補だけを残す", "BAND_CENTER との差が小さい順、同じなら mobility_weight の小さい順に並べる", "先頭を返す。残らなければ None（既定を採る）"],
#   "引数": {"tuning": "候補の一覧。各要素は mobility_weight、wins、losses を持つ辞書"},
#   "戻り値": {"candidate": "選んだ候補の辞書（勝率 rate を追加）。該当が無ければ None"}
# }
def select_candidate(tuning):
    scored = []
    for item in tuning:
        rate = decisive_rate(item["wins"], item["losses"])
        if in_moderate_band(rate):
            scored.append((abs(rate - BAND_CENTER), item["mobility_weight"], rate, item))
    if not scored:
        return None
    scored.sort(key=lambda entry: (entry[0], entry[1]))
    chosen = dict(scored[0][3])
    chosen["rate"] = scored[0][2]
    return chosen


# {
#   "責務": {"judge_held_out": "判定の対局の結果から完了条件 22 の合否を決める"},
#   "処理": ["決着局の勝ち数を得点として Wilson 区間を求める", "下限が判定の基準を超え、かつ決着の勝率が上限以下なら合格とする（圧倒しない）"],
#   "引数": {"wins": "判定の勝ち数", "losses": "判定の負け数（引き分けは含めない）"},
#   "戻り値": {"result": "rate、lower、upper、passed を持つ辞書"}
# }
def judge_held_out(wins, losses):
    n = wins + losses
    lower, upper = usi_match.wilson_interval(wins, n)
    rate = decisive_rate(wins, losses)
    return {
        "rate": rate,
        "lower": lower,
        "upper": upper,
        "passed": n > 0 and lower > PASS_LOWER_THRESHOLD and rate <= BAND_UPPER,
    }


# {
#   "責務": {"find_seed_conflicts": "測定に使う seed の基点どうしが近すぎる組を探す"},
#   "処理": ["基点を名前つきで受け取る", "全ての組について差を求める", "差が SEED_SPACING_GAMES 未満の組を返す"],
#   "引数": {"seed_bases": "測定名から seed_base への辞書"},
#   "戻り値": {"conflicts": "重なる恐れのある組（測定名の 2 つ組）の一覧"}
# }
def find_seed_conflicts(seed_bases):
    names = sorted(seed_bases)
    conflicts = []
    for i, first in enumerate(names):
        for second in names[i + 1:]:
            if abs(seed_bases[first] - seed_bases[second]) < SEED_SPACING_GAMES:
                conflicts.append((first, second))
    return conflicts


# 測定に使用済み、または予定の seed_base の記録（Issue #519。重なりの検査に使う）
# 0 と 100000 は既定の測定、400000 は調整、500000 は判定（mobility_weight=1 の 1 回だけ）で使用済み
USED_SEED_BASES = {
    "既定の測定 seed 0": 0,
    "既定の測定 held-out 100000": 100000,
    "調整 mobility_weight 400000": 400000,
    "判定 mobility_weight 500000": 500000,
}
# 残りの sweep の対象（Issue #519 の完了条件の一覧。値の範囲はまだ決めていない。対局基盤の実測後に決める）
SWEEP_PARAMS = (
    "noise_amplitude",
    "capture_weight",
    "occlusion_miss",
    "distraction",
    "candidate_limit",
    "exploration_budget",
)
# sweep の調整の基点の開始値（Issue #519。USED_SEED_BASES と重ならない帯を使う）
SWEEP_TUNING_START = 900000
# sweep の判定の基点の開始値（Issue #519。調整の帯と重ならない帯を使う）
SWEEP_HELD_OUT_START = 1100000
# パラメータどうしの基点の間隔（Issue #519。1 パラメータの局数 200 より十分大きく取る）
SWEEP_SEED_STEP = 1000


# {
#   "責務": {"plan_sweep_seeds": "残りの sweep の調整と判定の seed_base を、パラメータごとに分けて割り当てる"},
#   "処理": ["パラメータの並びの順に k を振る", "調整は SWEEP_TUNING_START + k * SWEEP_SEED_STEP、判定は SWEEP_HELD_OUT_START + k * SWEEP_SEED_STEP とする", "パラメータ名ごとに両方を辞書へ入れる"],
#   "引数": {"params": "パラメータ名の並び（既定は SWEEP_PARAMS）"},
#   "戻り値": {"plan": "パラメータ名から {tuning, held_out} の基点を持つ辞書"}
# }
def plan_sweep_seeds(params=SWEEP_PARAMS):
    plan = {}
    for k, name in enumerate(params):
        plan[name] = {
            "tuning": SWEEP_TUNING_START + k * SWEEP_SEED_STEP,
            "held_out": SWEEP_HELD_OUT_START + k * SWEEP_SEED_STEP,
        }
    return plan
