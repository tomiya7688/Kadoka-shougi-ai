"""World Model 学習データの読込と検査（JSON Lines、1行が1窓）。

形式は doc/ai/WORLD_MODEL_LEARNING_V1.md の「データ形式」に従う。形式が違う行は行番号つきで拒否する。
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass
from typing import Any, Iterable, List

import torch

from world_model import WorldModelSpec

POLICY_SUM_TOLERANCE = 1e-4  # 方策の各行の和の許容誤差（確率分布として扱うための検査値）


# {
#   "責務": {"WindowTensors": "学習用に揃えた窓の全体（テンソル）を保持する"},
#   "フィールド": {
#     "obs": "形状 (N, obs_dim)",
#     "actions": "形状 (N, K) の整数",
#     "rewards": "形状 (N, K)",
#     "policy": "形状 (N, K+1, action_dim)",
#     "value": "形状 (N, K+1)"
#   },
#   "補足": {"K": "unroll 長。全窓で同じ"}
# }
@dataclass(frozen=True)
class WindowTensors:
    obs: torch.Tensor
    actions: torch.Tensor
    rewards: torch.Tensor
    policy: torch.Tensor
    value: torch.Tensor

    # {
    #   "責務": {"__len__": "窓の数を返す"},
    #   "処理": ["obs の先頭次元を返す"],
    #   "引数": {},
    #   "戻り値": {"count": "窓の数"}
    # }
    def __len__(self) -> int:
        return int(self.obs.shape[0])


# {
#   "責務": {"check_window": "1窓の辞書を検査し、値の列として取り出す"},
#   "処理": [
#     "1: 必須キーが揃っているか見る",
#     "2: 観測・報酬・価値の長さと有限性・範囲を見る",
#     "3: 着手が 0 以上 action_dim 未満か見る",
#     "4: 方策の各行が確率分布か見る"
#   ],
#   "引数": {"record": "JSON から読んだ1窓の辞書", "spec": "入出力の大きさ", "unroll": "期待する K"},
#   "戻り値": {"parts": "(obs, actions, rewards, policy, value) の Python の列"},
#   "エラー": {"ValueError": "キー・長さ・値・範囲のどれかが形式に合わない"}
# }
def check_window(record: Any, spec: WorldModelSpec, unroll: int) -> tuple:
    if not isinstance(record, dict):
        raise ValueError("窓は JSON のオブジェクトにしてください")
    for key in ("obs", "actions", "rewards", "policy", "value"):
        if key not in record:
            raise ValueError(f"キー {key} がありません")
    obs = _finite_row(record["obs"], spec.obs_dim, "obs")
    actions = _int_row(record["actions"], unroll, "actions")
    for action in actions:
        if action < 0 or action >= spec.action_dim:
            raise ValueError(f"着手 {action} が 0 以上 {spec.action_dim} 未満ではありません")
    rewards = _finite_row(record["rewards"], unroll, "rewards")
    value = _finite_row(record["value"], unroll + 1, "value")
    for v in value:
        if v < -1.0 or v > 1.0:
            raise ValueError(f"価値 {v} が -1 以上 1 以下ではありません")
    policy_rows = record["policy"]
    if not isinstance(policy_rows, list) or len(policy_rows) != unroll + 1:
        raise ValueError(f"policy は {unroll + 1} 行にしてください")
    policy = []
    for row in policy_rows:
        probs = _finite_row(row, spec.action_dim, "policy")
        if any(p < 0.0 for p in probs):
            raise ValueError("policy に負の値があります")
        if abs(sum(probs) - 1.0) > POLICY_SUM_TOLERANCE:
            raise ValueError("policy の行の和が 1 ではありません")
        policy.append(probs)
    return obs, actions, rewards, policy, value


# {
#   "責務": {"_finite_row": "長さが一致する有限の実数の列を検査して返す"},
#   "処理": ["列か確認し、長さを見て、各値が有限かを見る"],
#   "引数": {"row": "JSON の値", "length": "期待する長さ", "name": "エラー文に出す項目名"},
#   "戻り値": {"values": "float の列"},
#   "エラー": {"ValueError": "列でない・長さが違う・有限でない"}
# }
def _finite_row(row: Any, length: int, name: str) -> List[float]:
    if not isinstance(row, list) or len(row) != length:
        raise ValueError(f"{name} は長さ {length} の列にしてください")
    values = []
    for item in row:
        if isinstance(item, bool) or not isinstance(item, (int, float)):
            raise ValueError(f"{name} に数でない値があります")
        number = float(item)
        if not math.isfinite(number):
            raise ValueError(f"{name} に有限でない値があります")
        values.append(number)
    return values


# {
#   "責務": {"_int_row": "長さが一致する整数の列を検査して返す"},
#   "処理": ["列か確認し、長さを見て、各値が整数かを見る"],
#   "引数": {"row": "JSON の値", "length": "期待する長さ", "name": "エラー文に出す項目名"},
#   "戻り値": {"values": "int の列"},
#   "エラー": {"ValueError": "列でない・長さが違う・整数でない"}
# }
def _int_row(row: Any, length: int, name: str) -> List[int]:
    if not isinstance(row, list) or len(row) != length:
        raise ValueError(f"{name} は長さ {length} の列にしてください")
    values = []
    for item in row:
        if isinstance(item, bool) or not isinstance(item, int):
            raise ValueError(f"{name} に整数でない値があります")
        values.append(item)
    return values


# {
#   "責務": {"windows_from_records": "読んだ窓の辞書の列から学習用のテンソルを作る"},
#   "処理": ["1: 窓を1つずつ検査する", "2: 検査した値をテンソルに積む", "3: 窓が1つも無ければ拒否する"],
#   "引数": {"records": "1窓ずつの辞書の列", "spec": "入出力の大きさ", "unroll": "窓の unroll 長 K"},
#   "戻り値": {"windows": "WindowTensors"},
#   "エラー": {"ValueError": "窓が無い、または1窓でも形式に合わない（行番号は load_windows が付ける）"}
# }
def windows_from_records(records: Iterable[Any], spec: WorldModelSpec, unroll: int) -> WindowTensors:
    if unroll < 1:
        raise ValueError("unroll は1以上にしてください")
    cols: dict[str, list] = {"obs": [], "actions": [], "rewards": [], "policy": [], "value": []}
    for record in records:
        obs, actions, rewards, policy, value = check_window(record, spec, unroll)
        cols["obs"].append(obs)
        cols["actions"].append(actions)
        cols["rewards"].append(rewards)
        cols["policy"].append(policy)
        cols["value"].append(value)
    if not cols["obs"]:
        raise ValueError("窓が1つもありません")
    return WindowTensors(
        obs=torch.tensor(cols["obs"], dtype=torch.float32),
        actions=torch.tensor(cols["actions"], dtype=torch.long),
        rewards=torch.tensor(cols["rewards"], dtype=torch.float32),
        policy=torch.tensor(cols["policy"], dtype=torch.float32),
        value=torch.tensor(cols["value"], dtype=torch.float32),
    )


# {
#   "責務": {"load_windows": "JSON Lines を読み、行番号つきで検査して学習用テンソルにする"},
#   "処理": ["1: 空行を除き、1行ずつ JSON として読む", "2: 窓の検査で失敗したら行番号を付けて拒否する", "3: 全行をテンソルにする"],
#   "引数": {"path": "JSON Lines のパス", "spec": "入出力の大きさ", "unroll": "窓の unroll 長 K"},
#   "戻り値": {"windows": "WindowTensors"},
#   "エラー": {"ValueError": "JSON として読めない行、または形式に合わない行（行番号つき）"}
# }
def load_windows(path: str, spec: WorldModelSpec, unroll: int) -> WindowTensors:
    records = []
    with open(path, encoding="utf-8") as handle:
        for number, line in enumerate(handle, start=1):
            text = line.strip()
            if not text:
                continue
            try:
                record = json.loads(text)
            except json.JSONDecodeError as error:
                raise ValueError(f"{number} 行目が JSON ではありません: {error}") from error
            try:
                check_window(record, spec, unroll)
            except ValueError as error:
                raise ValueError(f"{number} 行目: {error}") from error
            records.append(record)
    return windows_from_records(records, spec, unroll)
