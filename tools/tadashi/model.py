# 方策モデル（policy）: 観測ベクトルから、全行動語彙への提案スコア（logit）を出す。
# Torch の読み込み・デバイス選択・モデル構築は tools/learning_core（PyTorch 既定、CUDA があれば GPU、無ければ CPU）に任せる。

from __future__ import annotations

from typing import Any, Tuple

from tools.learning_core.device import Device, resolve_device
from tools.learning_core.models import ModelSpec, build_model

from .observation import OBSERVATION_DIM
from .vocab import ACTION_COUNT

# 中間層の幅（learning_core の width。隠れ幅は width*4）。近い既存 AI を参考にした仮の値（#318）
HIDDEN_WIDTH = 64  # 仮の値（#318）
# 残差ブロックの数。仮の値（#318）
HIDDEN_DEPTH = 2  # 仮の値（#318）
# 学習基盤の残差 MLP の種類名
MODEL_KIND = "residual_mlp"


# {
#   "責務": {"select_device": "learning_core の規約でデバイスを選ぶ（auto: CUDA があれば GPU、無ければ CPU）"},
#   "処理": ["環境変数 KADOKA_DEVICE か auto を使う", "learning_core の resolve_device で選ぶ"],
#   "引数": {"requested": "auto・cpu・gpu のいずれか。None なら環境変数または auto"},
#   "戻り値": {"device": "learning_core の Device（fallback_reason に GPU 未使用の理由）"}
# }
def select_device(requested=None) -> Device:
    return resolve_device(requested)


# {
#   "責務": {"model_spec": "観測と行動語彙の大きさから、学習基盤のモデル仕様を作る"},
#   "処理": ["観測を 1 行の平坦な入力（C=OBSERVATION_DIM, H=W=1）とする", "方策の出力次元を行動語彙の大きさにする"],
#   "引数": {"width": "隠れ層の幅の基準", "depth": "残差ブロック数"},
#   "戻り値": {"spec": "ModelSpec"}
# }
def model_spec(width: int = HIDDEN_WIDTH, depth: int = HIDDEN_DEPTH) -> ModelSpec:
    return ModelSpec(kind=MODEL_KIND, in_shape=(OBSERVATION_DIM, 1, 1), policy_dim=ACTION_COUNT, width=width, depth=depth)


# {
#   "責務": {"TadashiPolicy": "学習基盤のモデルを包み、観測から行動の logit だけを返す方策モデル"},
#   "フィールド": {"net": "learning_core の build_model が作ったモデル（forward は (logits, value) を返す）"},
#   "補足": ["value ヘッドは使わない（報酬は審判の合法・違法だけで、勝敗や価値を学習しない）", "入力は観測（駒の識別）のみで、駒の動きや禁則を示す特徴は含まない"]
# }
class TadashiPolicy:
    def __init__(self, net: Any) -> None:
        self.net = net

    # {
    #   "責務": {"__call__": "観測の行列から行動の logit を計算する（nn.Module と同じ呼び出し）"},
    #   "処理": ["net に通す", "logit だけを返す"],
    #   "引数": {"observations": "形状 (件数, OBSERVATION_DIM) のテンソル"},
    #   "戻り値": {"logits": "形状 (件数, ACTION_COUNT) のテンソル"}
    # }
    def __call__(self, observations: Any) -> Any:
        logits, _value = self.net(observations)
        return logits

    # {
    #   "責務": {"parameters": "学習対象のパラメータを返す"},
    #   "処理": ["net のパラメータを返す"],
    #   "引数": {},
    #   "戻り値": {"params": "パラメータの反復子"}
    # }
    def parameters(self):
        return self.net.parameters()

    # {
    #   "責務": {"state_dict": "重みの辞書を返す"},
    #   "処理": ["net の state_dict を返す"],
    #   "引数": {},
    #   "戻り値": {"state": "重みの辞書"}
    # }
    def state_dict(self):
        return self.net.state_dict()

    # {
    #   "責務": {"load_state_dict": "重みの辞書を読み込む"},
    #   "処理": ["net に読み込む"],
    #   "引数": {"state": "重みの辞書"},
    #   "戻り値": {}
    # }
    def load_state_dict(self, state) -> None:
        self.net.load_state_dict(state)

    # {
    #   "責務": {"to": "指定の装置へ移す"},
    #   "処理": ["net を装置へ移し、自分を返す"],
    #   "引数": {"device": "torch.device"},
    #   "戻り値": {"self": "自分"}
    # }
    def to(self, device) -> "TadashiPolicy":
        self.net = self.net.to(device)
        return self

    # {
    #   "責務": {"train": "学習モードにする"},
    #   "処理": ["net を学習モードにする"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def train(self) -> None:
        self.net.train()

    # {
    #   "責務": {"eval": "評価モードにする"},
    #   "処理": ["net を評価モードにする"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def eval(self) -> None:
        self.net.eval()


# {
#   "責務": {"build_policy": "乱数の種を固定して方策モデルを作り、指定の装置へ置く"},
#   "処理": ["learning_core の torch を読み込む", "乱数の種を設定する", "learning_core でモデルを作る", "装置へ移す"],
#   "引数": {"seed": "乱数の種", "device": "learning_core の Device", "width": "隠れ層の幅", "depth": "残差ブロック数"},
#   "戻り値": {"model": "初期化済みの方策モデル"}
# }
def build_policy(seed: int, device: Device, width: int = HIDDEN_WIDTH, depth: int = HIDDEN_DEPTH) -> TadashiPolicy:
    torch = device.torch
    # 同じ種から同じ初期重みを作り、再現できるようにする
    torch.manual_seed(seed)
    net = build_model(model_spec(width, depth))
    return TadashiPolicy(net).to(device.torch_device)


# {
#   "責務": {"log_probs_of": "指定した行動の対数確率を、観測ごとに取り出す"},
#   "処理": ["logit を log_softmax にする", "行動番号の位置の値を取り出す"],
#   "引数": {"torch": "torch モジュール", "logits": "logit のテンソル", "actions": "行動番号テンソル（件数分）"},
#   "戻り値": {"log_probs": "件数分の対数確率"}
# }
def log_probs_of(torch, logits: Any, actions: Any) -> Any:
    log_all = torch.log_softmax(logits, dim=-1)
    return log_all.gather(1, actions.unsqueeze(1)).squeeze(1)


# {
#   "責務": {"sample_actions": "1 件の観測から候補行動を温度 1 の確率で重複ありに抽出する（評価用）"},
#   "処理": ["softmax で確率にする", "multinomial で count 件抽出する"],
#   "引数": {"device": "learning_core の Device", "model": "方策モデル", "observation": "1件の観測（1次元の list か tensor）", "count": "抽出件数"},
#   "戻り値": {"actions": "抽出した行動番号（1次元、件数分）", "probs": "全行動語彙の確率（1次元）"}
# }
def sample_actions(device: Device, model: TadashiPolicy, observation: Any, count: int) -> Tuple[Any, Any]:
    torch = device.torch
    with torch.no_grad():
        logits = model(observation.unsqueeze(0)).squeeze(0)
        probs = torch.softmax(logits, dim=-1)
        actions = torch.multinomial(probs, count, replacement=True)
    return actions, probs
