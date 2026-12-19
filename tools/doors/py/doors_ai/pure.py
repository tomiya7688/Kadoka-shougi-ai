"""Pure 構成（#320）の 2 つの名前付き Technique の接続口。登録先の Technique 登録は #317 が担う。

入力は盤・持駒・手番だけで、評価の知識（駒価値・王の安全など）を入れない（audit_pure_input で確かめる）。
"""

from __future__ import annotations

from typing import Dict

from doors_ai.core import ModelHandle
from doors_ai.play import Player, direct_player, value_only_player

# Pure 構成の ID と、対応する手の選び方。Issue #317 の Technique 登録の依存（#317）
PURE_TECHNIQUES: Dict[str, Dict[str, str]] = {
    "pure_end_to_end_policy_value_v1": {
        "issue": "317",
        "selection": "direct",
        "description": "方策の最大の合法手（探索なし。Direct Policy Mode）",
    },
    "pure_giant_neural_evaluator_v1": {
        "issue": "317",
        "selection": "value_only",
        "description": "全合法手の子局面を価値モデルだけで評価し、最善の手（方策を使わない 1 手先読み）",
    },
}


# {
#   "責務": {"make_pure_player": "Pure 構成の ID から、その選び方の Player を作る"},
#   "処理": ["ID が登録されているか確かめる", "選び方に応じて direct_player か value_only_player を返す"],
#   "引数": {"pure_id": "Pure 構成の ID", "handle": "ModelHandle"},
#   "戻り値": {"player": "Player"},
#   "副作用": "なし",
#   "エラー": {"KeyError": "未登録の ID"}
# }
def make_pure_player(pure_id: str, handle: ModelHandle) -> Player:
    selection = PURE_TECHNIQUES[pure_id]["selection"]
    if selection == "direct":
        return direct_player(handle)
    return value_only_player(handle)
