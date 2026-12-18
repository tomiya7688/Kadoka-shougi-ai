# 方策モデル（policy）: 観測ベクトルから、全行動語彙への提案スコアを出す。
# 学習器は tools/learning_core の規約（Torch・GPU 自動選択・CPU フォールバック）に従う。
# 学習器の共通部品が無いため、本ファイルで device 選択を行い、GPU 未確認の旨を報告に残す。

from __future__ import annotations

from typing import Tuple

import torch
from torch import nn

from .observation import OBSERVATION_DIM
from .vocab import ACTION_COUNT

# 中間層の幅。近い既存 AI の値を参考にした仮の値（#318）
HIDDEN_WIDTH = 256
# 中間層の数。仮の値（#318）
HIDDEN_LAYERS = 2


# {
#   "責務": {"select_device": "利用できる最良の計算装置を選ぶ（GPU があれば CUDA、無ければ CPU）"},
#   "処理": ["CUDA が使えるか確かめる", "使えれば cuda、使えなければ cpu を返す"],
#   "引数": {},
#   "戻り値": {"device": "torch.device（cuda または cpu）"},
#   "補足": ["GPU 検証は利用可能な環境でのみ行える。この環境では GPU 未確認"]
# }
def select_device() -> torch.device:
    # GPU が無い環境では CPU で動かし、結果に GPU 未確認と残す
    if torch.cuda.is_available():
        return torch.device("cuda")
    return torch.device("cpu")


# {
#   "責務": {"TadashiPolicy": "観測ベクトルから行動語彙の提案スコア（logit）を出す多層パーセプトロン"},
#   "フィールド": {"net": "多層パーセプトロン本体"},
#   "補足": ["入力は観測（駒の識別）のみで、駒の動きや禁則を示す特徴は含まない"]
# }
class TadashiPolicy(nn.Module):
    def __init__(self, hidden_width: int = HIDDEN_WIDTH, hidden_layers: int = HIDDEN_LAYERS) -> None:
        super().__init__()
        layers: list = []
        width_in = OBSERVATION_DIM
        for _ in range(hidden_layers):
            layers.append(nn.Linear(width_in, hidden_width))
            layers.append(nn.ReLU())
            width_in = hidden_width
        layers.append(nn.Linear(width_in, ACTION_COUNT))
        self.net = nn.Sequential(*layers)

    # {
    #   "責務": {"forward": "観測の列から、行動語彙ごとの logit を計算する"},
    #   "処理": ["観測を net に通す"],
    #   "引数": {"observations": "形状 (件数, OBSERVATION_DIM) の float テンソル"},
    #   "戻り値": {"logits": "形状 (件数, ACTION_COUNT) のテンソル"}
    # }
    def forward(self, observations: torch.Tensor) -> torch.Tensor:
        return self.net(observations)


# {
#   "責務": {"log_probs_of": "指定した行動の対数確率を、観測ごとに取り出す"},
#   "処理": ["logit を log_softmax にする", "行動番号の位置の値を取り出す"],
#   "引数": {"model": "方策モデル", "observations": "観測テンソル", "actions": "行動番号テンソル（件数分）"},
#   "戻り値": {"log_probs": "件数分の対数確率"}
# }
def log_probs_of(model: TadashiPolicy, observations: torch.Tensor, actions: torch.Tensor) -> torch.Tensor:
    logits = model(observations)
    log_all = torch.log_softmax(logits, dim=-1)
    return log_all.gather(1, actions.unsqueeze(1)).squeeze(1)


# {
#   "責務": {"build_policy": "乱数の種を固定して方策モデルを作り、指定の装置へ置く"},
#   "処理": ["乱数の種を設定する", "モデルを作る", "装置へ移す"],
#   "引数": {"seed": "乱数の種", "device": "置く装置"},
#   "戻り値": {"model": "初期化済みの方策モデル"}
# }
def build_policy(seed: int, device: torch.device) -> TadashiPolicy:
    # 同じ種から同じ初期重みを作り、再現できるようにする
    torch.manual_seed(seed)
    model = TadashiPolicy()
    return model.to(device)


# {
#   "責務": {"sample_actions": "観測から候補行動を温度 1 の確率で重複ありに抽出する"},
#   "処理": ["softmax で確率にする", "multinomial で k 件抽出する"],
#   "引数": {"model": "方策モデル", "observation": "1件の観測テンソル（1次元）", "count": "抽出件数"},
#   "戻り値": {"actions": "抽出した行動番号（1次元、件数分）", "probs": "全行動語彙の確率（1次元）"}
# }
def sample_actions(model: TadashiPolicy, observation: torch.Tensor, count: int) -> Tuple[torch.Tensor, torch.Tensor]:
    with torch.no_grad():
        logits = model(observation.unsqueeze(0)).squeeze(0)
        probs = torch.softmax(logits, dim=-1)
        actions = torch.multinomial(probs, count, replacement=True)
    return actions, probs
