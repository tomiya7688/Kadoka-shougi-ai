# 学習器: 方策モデルが自分で候補手を提案し、審判の合法・違法の二値だけを報酬として更新する（closed loop）。
# 勝敗・駒得・評価値は報酬に入れない。学習に使う情報は TrainingEnvironment の応答だけである。

from __future__ import annotations

import json
from dataclasses import dataclass, asdict
from pathlib import Path
from typing import Dict, List

import torch

from .env import TrainingEnvironment
from .model import TadashiPolicy, build_policy, log_probs_of, sample_actions
from .observation import encode_observation
from .vocab import index_to_usi

# 報酬の値: 合法 +1、違法 -1（タダシサノウタの主学習信号。タダシサノウタ manifest と一致させる）
REWARD_LEGAL = 1.0
REWARD_ILLEGAL = -1.0
# チェックポイントの形式名
CHECKPOINT_FORMAT = "kadoka.tadashi.checkpoint.v1"


# {
#   "責務": {"TrainConfig": "学習の設定値を1つにまとめる"},
#   "フィールド": {
#     "steps": "更新の回数",
#     "positions_per_step": "1回の更新で使う局面数",
#     "samples_per_position": "局面ごとに提案させる候補手の数",
#     "learning_rate": "Adam の学習率",
#     "seed": "乱数の種"
#   },
#   "補足": ["既定値は #318 の仮の値。学習曲線の測定で確定する"]
# }
@dataclass
class TrainConfig:
    steps: int = 20  # 仮の値（#318）
    positions_per_step: int = 8  # 仮の値（#318）
    samples_per_position: int = 8  # 仮の値（#318）
    learning_rate: float = 1e-3  # 仮の値（#318）
    seed: int = 0


# {
#   "責務": {"reward_from_bit": "審判の合法・違法の1ビットを報酬へ変換する唯一の経路"},
#   "処理": ["1 なら合法の報酬、0 なら違法の報酬を返す", "それ以外は受け付けない"],
#   "引数": {"bit": "審判の応答（1 か 0）"},
#   "戻り値": {"reward": "合法 +1.0、違法 -1.0"},
#   "エラー": {"不正なビット": "1 でも 0 でもない値は ValueError"},
#   "補足": ["勝敗・駒得・評価値を引数に取らない（禁止事項を型で防ぐ）"]
# }
def reward_from_bit(bit: int) -> float:
    if bit == 1:
        return REWARD_LEGAL
    if bit == 0:
        return REWARD_ILLEGAL
    raise ValueError(f"審判のビットが不正です: {bit}")


# {
#   "責務": {"train_step": "局面群から候補手を提案させ、合法・違法の報酬で方策を1回更新する"},
#   "処理": ["局面の観測を作る", "モデルから候補手を抽出する", "審判で各候補の合否を得る", "局面ごとの平均報酬を基準にする", "優位性で対数確率を重み付けして更新する"],
#   "引数": {"model": "方策モデル", "optimizer": "Adam", "env": "学習用の審判（二値のみ）", "positions": "局面 SFEN の列", "config": "学習設定", "device": "計算装置", "rng": "乱数生成器"},
#   "戻り値": {"stats": "legal_rate（提案の合法率）と mean_reward を含む辞書"},
#   "副作用": {"モデル": "重みを1回更新する"}
# }
def train_step(model: TadashiPolicy, optimizer, env: TrainingEnvironment, positions: List[str], config: TrainConfig, device: torch.device) -> Dict[str, float]:
    observations = torch.tensor([encode_observation(sfen) for sfen in positions], dtype=torch.float32, device=device)
    logits = model(observations)
    # 候補手は現在の方策から重複ありで抽出する（審判の結果は勾配に入れない）
    with torch.no_grad():
        probs = torch.softmax(logits, dim=-1)
        sampled = torch.multinomial(probs.reshape(len(positions), -1), config.samples_per_position, replacement=True)
    rewards = torch.zeros_like(sampled, dtype=torch.float32)
    for row, sfen in enumerate(positions):
        usis = [index_to_usi(int(action)) for action in sampled[row].tolist()]
        bits = env.judge_batch(sfen, usis)
        rewards[row] = torch.tensor([reward_from_bit(bit) for bit in bits], dtype=torch.float32)
    # 局面ごとの平均を基準にして分散を下げる（基準は報酬だけから作る）
    advantage = (rewards - rewards.mean(dim=1, keepdim=True)).to(device)
    log_all = torch.log_softmax(logits, dim=-1)
    chosen = log_all.gather(1, sampled.to(device))
    loss = -(advantage * chosen).mean()
    optimizer.zero_grad()
    loss.backward()
    optimizer.step()
    legal_rate = float((rewards == REWARD_LEGAL).float().mean())
    return {"legal_rate": legal_rate, "mean_reward": float(rewards.mean()), "loss": float(loss.detach())}


# {
#   "責務": {"train": "設定の回数だけ train_step を繰り返し、学習曲線を返す"},
#   "処理": ["Adam を作る", "局面を順に切り出して train_step を呼ぶ", "各回の統計を記録する"],
#   "引数": {"model": "方策モデル", "env": "学習用の審判", "positions": "学習に使う局面の列", "config": "学習設定", "device": "計算装置"},
#   "戻り値": {"curve": "各回の統計の列（step・legal_rate・mean_reward・loss）"},
#   "副作用": {"モデル": "重みを更新する"},
#   "エラー": {"局面不足": "局面が positions_per_step より少ない場合は ValueError"}
# }
def train(model: TadashiPolicy, env: TrainingEnvironment, positions: List[str], config: TrainConfig, device: torch.device) -> List[Dict[str, float]]:
    if len(positions) < config.positions_per_step:
        raise ValueError("局面数が positions_per_step より少ないです")
    optimizer = torch.optim.Adam(model.parameters(), lr=config.learning_rate)
    curve: List[Dict[str, float]] = []
    cursor = 0
    for step in range(config.steps):
        # 局面を周回して使う（同じ局面が続けて入らないよう順に切る）
        batch = [positions[(cursor + i) % len(positions)] for i in range(config.positions_per_step)]
        cursor = (cursor + config.positions_per_step) % len(positions)
        stats = train_step(model, optimizer, env, batch, config, device)
        curve.append({"step": step, **stats})
    return curve


# {
#   "責務": {"save_checkpoint": "重みと設定を1ファイルの checkpoint として保存する"},
#   "処理": ["形式名・設定・重みを辞書にまとめる", "torch.save で書く"],
#   "引数": {"path": "保存先のパス", "model": "保存する方策モデル", "config": "学習設定（dataclass）"},
#   "戻り値": {"path": "保存したパス"},
#   "副作用": {"ファイル": "指定のパスへ書き込む"}
# }
def save_checkpoint(path: Path, model: TadashiPolicy, config: TrainConfig) -> Path:
    payload = {
        "format": CHECKPOINT_FORMAT,
        "config": asdict(config),
        "state_dict": {key: value.detach().cpu() for key, value in model.state_dict().items()},
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    torch.save(payload, path)
    return path


# {
#   "責務": {"load_checkpoint": "checkpoint を読み、同じ重みの方策モデルを作る"},
#   "処理": ["ファイルを読む", "形式名を確かめる", "モデルを作って重みを読み込む"],
#   "引数": {"path": "読むパス", "device": "置く装置"},
#   "戻り値": {"model": "読み込んだ方策モデル", "config": "保存時の学習設定の辞書"},
#   "エラー": {"形式違い": "形式名が CHECKPOINT_FORMAT でなければ ValueError"}
# }
def load_checkpoint(path: Path, device: torch.device):
    payload = torch.load(path, map_location="cpu", weights_only=False)
    if payload.get("format") != CHECKPOINT_FORMAT:
        raise ValueError(f"checkpoint の形式が違います: {payload.get('format')}")
    model = TadashiPolicy().to(device)
    model.load_state_dict(payload["state_dict"])
    return model, payload["config"]


# {
#   "責務": {"reset_policy": "未学習の方策モデルへ戻す（同じ種なら同じ初期重み）"},
#   "処理": ["種から初期化したモデルを作る"],
#   "引数": {"seed": "乱数の種", "device": "置く装置"},
#   "戻り値": {"model": "未学習の方策モデル"}
# }
def reset_policy(seed: int, device: torch.device) -> TadashiPolicy:
    return build_policy(seed, device)


# {
#   "責務": {"write_metrics": "学習と評価の結果を JSON として保存する"},
#   "処理": ["ディレクトリを作る", "JSON を書く"],
#   "引数": {"path": "保存先", "payload": "結果の辞書"},
#   "戻り値": {"path": "保存したパス"},
#   "副作用": {"ファイル": "指定のパスへ書き込む"}
# }
def write_metrics(path: Path, payload: dict) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    return path
