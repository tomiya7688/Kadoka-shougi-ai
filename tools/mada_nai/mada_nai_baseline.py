#!/usr/bin/env python3
"""「まだない世界」の Standard baseline（GTX1080 級）の構成値を持ち、構成が上限内かを検査する。値は仮置きで、実測後に定義する。"""

from __future__ import annotations

# GTX1080 のビデオメモリ上限（MB）。GTX1080 は 8GB のため 8192 とする。
GTX1080_VRAM_MB = 8192
# 以下の値はすべて仮の値。本文に具体値が無いため #301 で実測後に確定する。
STANDARD_BASELINE = {
    "vram_limit_mb": 8192,  # 仮の値 #301
    "time_per_move_ms": 1000,  # 仮の値 #301
    "latent_dim": 256,  # 仮の値 #301
    "unroll_steps": 5,  # 仮の値 #301（#500 の初期比較値）
    "simulations": 200,  # 仮の値 #301
    "replay_capacity": 100000,  # 仮の値 #301
}


# {
#   "責務": {"BaselineError": "Standard 構成の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"BaselineError": "構成の値が欠落・不正、または上限を超えるとき送出される"}
# }
class BaselineError(ValueError):
    pass


# {
#   "責務": {"validate_baseline": "Standard 構成の項目が揃い、GTX1080 級の上限を超えないかを検査する"},
#   "処理": ["必要な項目が正の整数かを検査する", "vram_limit_mb が GTX1080 の上限を超えないかを検査する"],
#   "引数": {"config": "構成の辞書"},
#   "戻り値": {"reasons": "不備の理由の配列。空なら合格"},
#   "エラー": {}
# }
def validate_baseline(config) -> list[str]:
    if not isinstance(config, dict):
        return ["構成がオブジェクトではありません"]
    reasons: list[str] = []
    for key in STANDARD_BASELINE:
        value = config.get(key)
        if isinstance(value, bool) or not isinstance(value, int) or value <= 0:
            reasons.append(f"{key} が 1 以上の整数ではありません")
    vram = config.get("vram_limit_mb")
    if isinstance(vram, int) and not isinstance(vram, bool) and vram > GTX1080_VRAM_MB:
        reasons.append(f"vram_limit_mb が GTX1080 の上限 {GTX1080_VRAM_MB} MB を超えています")
    return reasons


# {
#   "責務": {"standard_config": "検査済みの Standard 構成の複製を返す"},
#   "処理": ["既定の構成を複製する", "複製を検査する"],
#   "引数": {},
#   "戻り値": {"config": "Standard 構成の辞書（複製）"},
#   "エラー": {"BaselineError": "既定の構成が不備のとき送出される"}
# }
def standard_config() -> dict:
    config = dict(STANDARD_BASELINE)
    reasons = validate_baseline(config)
    if reasons:
        raise BaselineError("Standard 構成が不備です: " + "; ".join(reasons))
    return config
