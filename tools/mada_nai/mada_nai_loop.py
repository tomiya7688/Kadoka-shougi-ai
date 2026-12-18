#!/usr/bin/env python3
"""「まだない世界」の強さ改善 loop の採否を、学習プロファイルと採用判定（adoption_gate）で決める。学習そのものは起動しない。"""

from __future__ import annotations

import sys
from fractions import Fraction
from pathlib import Path

# 既存の league_learning の部品を import できるようにする。
REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "league_learning"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import adoption_gate  # noqa: E402
import learning_profile  # noqa: E402

from mada_nai_definition import OFFICIAL_ID  # noqa: E402

# 改善判定に使う指標。#301 の評価のうち、同一 compute の勝率を採用指標にする。
LOOP_METRIC = "win_rate"


# {
#   "責務": {"LoopError": "改善 loop の入力の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"LoopError": "プロファイルが不備、ai_id が違う、または採用指標が win_rate でないとき送出される"}
# }
class LoopError(ValueError):
    pass


# {
#   "責務": {"judge_improvement": "学習前後の統計から、更新を採用するか戻すかを決める"},
#   "処理": ["学習プロファイルを検査する", "ai_id が「まだない世界」か検査する", "採用指標が win_rate か検査する", "adoption_gate.judge で前後の勝率を比べる"],
#   "引数": {"profile": "学習プロファイルの辞書", "before": "学習前の統計（games・a_win・time_forfeit_loss）", "after": "学習後の統計（同じ項目）"},
#   "戻り値": {"result": "adoption_gate.judge の判定辞書", "exit_code": "0 採用・1 不採用・2 判定不能"},
#   "エラー": {"LoopError": "プロファイルが不備、ai_id が違う、または採用指標が対象外のとき送出される"}
# }
def judge_improvement(profile, before: dict, after: dict) -> tuple[dict, int]:
    reasons = learning_profile.validate_profile(profile)
    if reasons:
        raise LoopError("学習プロファイルが不備です: " + "; ".join(reasons))
    if profile.get("ai_id") != OFFICIAL_ID:
        raise LoopError(f"ai_id が {OFFICIAL_ID} ではありません: {profile.get('ai_id')}")
    adoption = profile["adoption"]
    if adoption["metric"] != LOOP_METRIC:
        raise LoopError(f"改善 loop の採用指標は {LOOP_METRIC} のみです: {adoption['metric']}")
    # 閾値は JSON の数をそのまま分数にする（浮動小数の誤差を持ち込まない）。
    min_gain = Fraction(str(adoption["min_gain"]))
    return adoption_gate.judge(
        LOOP_METRIC, min_gain, adoption["min_games"], before, after
    )
