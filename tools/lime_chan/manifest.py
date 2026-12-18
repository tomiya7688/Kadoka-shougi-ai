"""ライムちゃんの公式 AI manifest と、既定の設定値（仮の値の一覧）を定める（Issue #310）。"""

from __future__ import annotations

from typing import Any, Mapping

from schema import AI_ID, AI_NAME, GENERIC_PRESET_PREFIX, ISSUE_NUMBER

# 既定の設定値。すべて Issue #310 の設計から決めた仮の値で、実測で調整する（同じ行に Issue 番号を書く）。
DEFAULT_SETTINGS: dict[str, Any] = {
    # 根本原因の候補の採用下限（0 から 1）。仮の値: #310
    "root_cause_min_score": 0.5,
    # 高確信の誤り（確信度の下限）。仮の値: #310
    "high_confidence_threshold": 0.8,
    # 僅差とみなす評価差（センチポーン）。仮の値: #310
    "close_margin_cp": 30,
    # 評価器の割れ具合の下限。仮の値: #310
    "disagreement_threshold": 0.5,
    # 評価の急落の閾値（センチポーン）。仮の値: #310（#52 と同じ値から開始）
    "eval_drop_threshold_cp": 300,
    # 敗着の後悔量の上限（センチポーン。これ以上は 1 とみなす）。仮の値: #310
    "regret_cap_cp": 300,
    # 敵対的な局面のスコアの重み（後悔、不確実性、敗率）。仮の値: #310
    "adversarial_weights": {"regret": 0.4, "uncertainty": 0.3, "loss_probability": 0.3},
    # 1 回の近傍生成で作る変種の上限。仮の値: #310
    "neighbor_limit": 8,
    # 学習バッチの比率（既定）。仮の値: #310
    "curriculum_mix": {
        "general_replay": 0.4,
        "recent_failures": 0.2,
        "historical_hard": 0.15,
        "generated_adversarial": 0.15,
        "random_audit": 0.1,
    },
    # 通常局面の再生の最低比率。仮の値: #310
    "general_replay_min": 0.3,
    # 難易度を上げる成功率と下げる成功率。仮の値: #310
    "difficulty_up_rate": 0.8,
    "difficulty_down_rate": 0.3,
    # 同一条件の A/B の最少対局数と最低勝率。仮の値: #310
    "ab_min_games": 200,
    "ab_min_win_rate": 0.55,
    # held-out の改善の最低量と、他の集合で許す悪化の幅。仮の値: #310
    "heldout_min_gain": 0.02,
    "regression_tolerance": 0.01,
    # 全体の定期ベンチマークの周期（周期の数）。仮の値: #310
    "benchmark_period": 5,
    # exploiter の寿命（周期の数）と、1 回に作る上限。仮の値: #310
    "exploiter_lifetime_cycles": 3,
    "exploiter_max_count": 4,
}

# 昇格の判定に必要な 5 つの集合（Issue #310 の Generalization Gate）。
GATE_SETS = (
    "training_adversarial",
    "heldout_mutation",
    "unseen_opponent",
    "normal_league",
    "old_regression",
)

# 汎用 Preset（Issue #302）から参照する ID。ライムちゃん自身は Preset として登録しない。
GENERIC_PRESET_REFS = (  # 接続点: #302（汎用 Preset は未実装。ここでは参照の ID だけを置く）
    GENERIC_PRESET_PREFIX + "failure_analyzer",
    GENERIC_PRESET_PREFIX + "adversarial_generator",
    GENERIC_PRESET_PREFIX + "hard_negative_miner",
    GENERIC_PRESET_PREFIX + "regression_suite",
)


# {
#   "責務": {"build_manifest": "ライムちゃんの公式 AI manifest を組み立てる"},
#   "処理": ["ID・名前・Issue・種別を書く", "基本構成（探索の共通契約、履歴の参照先）を書く", "汎用 Preset の参照を書く", "既定の設定を書く"],
#   "戻り値": {"manifest": "JSON にできる manifest の辞書"},
#   "補足": ["official/lime_chan/manifest.json はこの関数の出力と一致させる（テストで検査する）"]
# }
def build_manifest() -> dict[str, Any]:
    return {
        "id": AI_ID,
        "name": AI_NAME,
        "issue": ISSUE_NUMBER,
        "kind": "official_ai",
        "role": {"playable": True, "trainer": True, "training_center": True},
        "base": {
            "engine_interface": "kadoka::shogi::Engine（SearchRequest と履歴の参照）",
            "history_source": "#217",
            "league_gate": "tools/league_learning/adoption_gate.py の方針に従う",
        },
        "generic_preset_refs": list(GENERIC_PRESET_REFS),
        "registered_as_preset": False,
        "failure_loop": ["play_or_benchmark", "failure", "analysis", "cluster", "adversarial", "focused_training", "retest", "generalization_gate", "league"],
        "gate_sets": list(GATE_SETS),
        "settings": DEFAULT_SETTINGS,
        "architecture_change_log": [],
        "provisional_issue": ISSUE_NUMBER,  # 仮の値の Issue: #310
    }


# {
#   "責務": {"validate_manifest": "manifest が公式 AI の契約を満たすか検査する"},
#   "処理": [
#     "ID・名前・Issue・種別を検査する",
#     "汎用 Preset として登録されていないか検査する",
#     "Preset の参照が汎用の接頭辞で始まるか検査する",
#     "5 つの昇格集合が揃っているか検査する",
#     "構成の変更履歴が一覧であるか検査する"
#   ],
#   "引数": {"manifest": "検査する manifest の辞書"},
#   "戻り値": {"manifest": "検査を通った同じ辞書"},
#   "エラー": {"ValueError": "契約に違反するとき（理由を文言に含める）"}
# }
def validate_manifest(manifest: Mapping[str, Any]) -> Mapping[str, Any]:
    if manifest.get("id") != AI_ID or manifest.get("name") != AI_NAME:
        raise ValueError("id と name が公式 AI の定義と一致しません")
    if manifest.get("issue") != ISSUE_NUMBER or manifest.get("kind") != "official_ai":
        raise ValueError("issue と kind が公式 AI の定義と一致しません")
    if manifest.get("registered_as_preset") is not False:
        raise ValueError("ライムちゃんは汎用 Preset として登録しません（Issue #302 との分離）")
    refs = manifest.get("generic_preset_refs")
    if not isinstance(refs, list) or not all(isinstance(ref, str) and ref.startswith(GENERIC_PRESET_PREFIX) for ref in refs):
        raise ValueError("generic_preset_refs は汎用 Preset の接頭辞で始まる ID の一覧にしてください")
    if sorted(manifest.get("gate_sets", [])) != sorted(GATE_SETS):
        raise ValueError("gate_sets は 5 つの昇格集合と一致させてください")
    if not isinstance(manifest.get("architecture_change_log"), list):
        raise ValueError("architecture_change_log は一覧で書いてください")
    return manifest
