# 学習器: 方策モデルが自分で候補手を提案し、審判の合法・違法の二値だけを報酬・教師として更新する（closed loop）。
# 勝敗・駒得・評価値は報酬に入れない。学習に使う情報は TrainingEnvironment の応答だけである。
# 損失の種類: pg（方策勾配。RL のみの比較対象）、bce（候補手ごとの合法・違法の二値分類を、同じ logit に対して行う）、pg+bce。

from __future__ import annotations

from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Dict, List

from tools.learning_core.device import Device
from tools.learning_core.trainer import load_checkpoint as lc_load_checkpoint
from tools.learning_core.trainer import save_checkpoint as lc_save_checkpoint

from .env import TrainingEnvironment
from .model import TadashiPolicy, build_policy
from .observation import encode_observation
from .vocab import index_to_usi

# 報酬の値: 合法 +1、違法 -1（タダシサノウタ manifest と一致させる）
REWARD_LEGAL = 1.0
REWARD_ILLEGAL = -1.0
# チェックポイントの形式名
CHECKPOINT_FORMAT = "kadoka.tadashi.checkpoint.v1"
# 損失の種類。pg は方策勾配（RL のみ）、bce は二値の合法性目的、pg+bce は両方
LOSS_KINDS = ("pg", "bce", "pg+bce")


# {
#   "責務": {"TrainConfig": "学習の設定値を1つにまとめる"},
#   "フィールド": {
#     "steps": "更新の回数",
#     "positions_per_step": "1回の更新で使う局面数",
#     "samples_per_position": "局面ごとに提案させる候補手の数",
#     "learning_rate": "Adam の学習率",
#     "seed": "乱数の種",
#     "loss": "損失の種類（pg・bce・pg+bce）",
#     "width": "モデルの幅の基準",
#     "depth": "残差ブロック数"
#   },
#   "補足": ["既定値は #318 の仮の値。学習曲線と未見局面の測定で確定する"]
# }
@dataclass
class TrainConfig:
    steps: int = 20  # 仮の値（#318）
    positions_per_step: int = 8  # 仮の値（#318）
    samples_per_position: int = 8  # 仮の値（#318）
    learning_rate: float = 1e-3  # 仮の値（#318）
    seed: int = 0
    loss: str = "pg"
    width: int = 64  # 仮の値（#318）
    depth: int = 2  # 仮の値（#318）


# {
#   "責務": {"reward_from_bit": "審判の合法・違法の1ビットを報酬へ変換する唯一の経路"},
#   "処理": ["1 なら合法の報酬、0 なら違法の報酬を返す", "それ以外は受け付けない"],
#   "引数": {"bit": "審判の応答（1 か 0）"},
#   "戻り値": {"reward": "合法 +1.0、違法 -1.0"},
#   "エラー": {"ValueError": "1 でも 0 でもない値"},
#   "補足": ["勝敗・駒得・評価値を引数に取らない（禁止事項を型で防ぐ）"]
# }
def reward_from_bit(bit: int) -> float:
    if bit == 1:
        return REWARD_LEGAL
    if bit == 0:
        return REWARD_ILLEGAL
    raise ValueError(f"審判のビットが不正です: {bit}")


# {
#   "責務": {"balanced_bce": "候補手の合法・違法の二値について、両クラスを等しく重んじた二値交差エントロピーを返す"},
#   "処理": ["正例（合法）と負例（違法）の損失の平均をそれぞれ取る", "どちらかが無い時はある側だけを使う", "二つの平均を足して 2 で割る"],
#   "引数": {"torch": "torch モジュール", "logits": "候補手の logit（件数）", "bits": "審判のビット（件数、0 か 1 の float）"},
#   "戻り値": {"loss": "スカラーの損失"},
#   "補足": ["合法手は提案の少数派になりやすいため、クラスの不均衡を損失の重みで補う（仮の方式、#318）"]
# }
def balanced_bce(torch, logits, bits):
    per = torch.nn.functional.binary_cross_entropy_with_logits(logits, bits, reduction="none")
    pos = bits > 0.5
    neg = ~pos
    terms = []
    if bool(pos.any()):
        terms.append(per[pos].mean())
    if bool(neg.any()):
        terms.append(per[neg].mean())
    return sum(terms) / len(terms)


# {
#   "責務": {"train_step": "局面群から候補手を提案させ、審判の二値で方策を1回更新する"},
#   "処理": ["局面の観測を作る", "モデルの logit から候補手を抽出する（勾配なし）", "審判で各候補の合否を得る", "設定の損失（pg・bce・pg+bce）を計算する", "Adam で1回更新する"],
#   "引数": {"device": "learning_core の Device", "model": "方策モデル", "optimizer": "Adam", "env": "学習用の審判（二値のみ）", "positions": "局面 SFEN の列", "config": "学習設定"},
#   "戻り値": {"stats": "legal_rate（提案の合法率）・mean_reward・loss を含む辞書"},
#   "副作用": {"モデル": "重みを1回更新する"},
#   "エラー": {"ValueError": "loss が LOSS_KINDS に無い"}
# }
def train_step(device: Device, model: TadashiPolicy, optimizer, env: TrainingEnvironment, positions: List[str], config: TrainConfig) -> Dict[str, float]:
    if config.loss not in LOSS_KINDS:
        raise ValueError(f"損失の種類が未知です: {config.loss}")
    torch = device.torch
    tdev = device.torch_device
    observations = torch.tensor([encode_observation(sfen) for sfen in positions], dtype=torch.float32, device=tdev)
    logits = model(observations)
    # 候補手は現在の方策から重複ありで抽出する（審判の結果は勾配に入れない）
    with torch.no_grad():
        probs = torch.softmax(logits, dim=-1)
        sampled = torch.multinomial(probs, config.samples_per_position, replacement=True)
    bits_rows = []
    for row, sfen in enumerate(positions):
        usis = [index_to_usi(int(action)) for action in sampled[row].tolist()]
        bits_rows.append(env.judge_batch(sfen, usis))
    bits = torch.tensor(bits_rows, dtype=torch.float32, device=tdev)
    rewards = torch.where(bits > 0.5, REWARD_LEGAL, REWARD_ILLEGAL)
    loss = 0.0
    if "pg" in config.loss:
        # 局面ごとの平均報酬を基準にして分散を下げる（基準は審判の応答だけから作る）
        advantage = rewards - rewards.mean(dim=1, keepdim=True)
        chosen = torch.log_softmax(logits, dim=-1).gather(1, sampled)
        loss = loss - (advantage * chosen).mean()
    if "bce" in config.loss:
        loss = loss + balanced_bce(torch, logits.gather(1, sampled), bits)
    optimizer.zero_grad()
    loss.backward()
    optimizer.step()
    legal_rate = float(bits.mean())
    return {"legal_rate": legal_rate, "mean_reward": float(rewards.mean()), "loss": float(loss.detach())}


# {
#   "責務": {"train": "設定の回数だけ train_step を繰り返し、学習曲線を返す"},
#   "処理": ["Adam を作る", "局面を周回して切り出し train_step を呼ぶ", "各回の統計を記録する"],
#   "引数": {"device": "learning_core の Device", "model": "方策モデル", "env": "学習用の審判", "positions": "学習に使う局面の列", "config": "学習設定"},
#   "戻り値": {"curve": "各回の統計の列（step・legal_rate・mean_reward・loss）", "optimizer": "学習に使った Adam（checkpoint 保存用）"},
#   "副作用": {"モデル": "重みを更新する"},
#   "エラー": {"ValueError": "局面数が positions_per_step より少ない"}
# }
def train(device: Device, model: TadashiPolicy, env: TrainingEnvironment, positions: List[str], config: TrainConfig):
    if len(positions) < config.positions_per_step:
        raise ValueError("局面数が positions_per_step より少ないです")
    optimizer = device.torch.optim.Adam(model.parameters(), lr=config.learning_rate)
    curve: List[Dict[str, float]] = []
    cursor = 0
    for step in range(config.steps):
        # 局面を周回して使う（順に切り出す）
        batch = [positions[(cursor + i) % len(positions)] for i in range(config.positions_per_step)]
        cursor = (cursor + config.positions_per_step) % len(positions)
        stats = train_step(device, model, optimizer, env, batch, config)
        curve.append({"step": step, **stats})
    return curve, optimizer


# {
#   "責務": {"save_checkpoint": "重み・最適化器・設定を learning_core の形式で保存する"},
#   "処理": ["設定と形式名を meta にまとめる", "learning_core の save_checkpoint で書く"],
#   "引数": {"path": "保存先", "device": "learning_core の Device", "model": "方策モデル", "optimizer": "Adam", "config": "学習設定"},
#   "戻り値": {"path": "保存したパス"},
#   "副作用": {"ファイル": "指定のパスへ書き込む"}
# }
def save_checkpoint(path: Path, device: Device, model: TadashiPolicy, optimizer, config: TrainConfig) -> Path:
    meta = {"format": CHECKPOINT_FORMAT, "config": asdict(config)}
    lc_save_checkpoint(path, device, model, optimizer, meta)
    return path


# {
#   "責務": {"load_checkpoint": "checkpoint を読み、同じ重みの方策モデルを作る"},
#   "処理": ["同じ構成のモデルを作る", "learning_core の load_checkpoint で重みを戻す", "形式名を確かめる"],
#   "引数": {"path": "読むパス", "device": "learning_core の Device", "config": "構成を決める学習設定"},
#   "戻り値": {"model": "読み込んだ方策モデル", "meta": "保存時の meta"},
#   "エラー": {"ValueError": "形式名が CHECKPOINT_FORMAT でない"}
# }
def load_checkpoint(path: Path, device: Device, config: TrainConfig):
    model = build_policy(config.seed, device, config.width, config.depth)
    optimizer = device.torch.optim.Adam(model.parameters(), lr=config.learning_rate)
    meta = lc_load_checkpoint(path, device, model, optimizer)
    if meta.get("format") != CHECKPOINT_FORMAT:
        raise ValueError(f"checkpoint の形式が違います: {meta.get('format')}")
    return model, meta


# {
#   "責務": {"reset_policy": "未学習の方策モデルへ戻す（同じ種なら同じ初期重み）"},
#   "処理": ["種から初期化したモデルを作る"],
#   "引数": {"seed": "乱数の種", "device": "learning_core の Device", "config": "構成を決める学習設定"},
#   "戻り値": {"model": "未学習の方策モデル"}
# }
def reset_policy(seed: int, device: Device, config: TrainConfig) -> TadashiPolicy:
    return build_policy(seed, device, config.width, config.depth)


# {
#   "責務": {"write_metrics": "学習と評価の結果を JSON として保存する"},
#   "処理": ["ディレクトリを作る", "JSON を書く"],
#   "引数": {"path": "保存先", "payload": "結果の辞書"},
#   "戻り値": {"path": "保存したパス"},
#   "副作用": {"ファイル": "指定のパスへ書き込む"}
# }
def write_metrics(path: Path, payload: dict) -> Path:
    import json

    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    return path
