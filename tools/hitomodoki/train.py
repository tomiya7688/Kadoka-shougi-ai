"""ヒトモドキの学習・評価・事前学習（Issue #315 の A/B 5 条件と Policy/Value）。

学習器 tools/learning_core の因果系列 Transformer と device 選択を使う。GPU があれば GPU、無ければ CPU で動く。
条件（同じ parameter 数・同じ設定で比べる）:
  position_only（現在盤面だけ）、last_n（直近 N 手）、full（全履歴）、full_clock（全履歴＋時間）、full_trace（全履歴＋評価）。
"""

from __future__ import annotations

import hashlib
import random
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch
from torch.nn import functional as F

from learning_core.device import Device, resolve_device
from learning_core.sequence import SequenceSpec, build_sequence_model, causal_mask

from .game_record import encode_positions, extra_dim, own_league_records, truncate_record
from .usi_tokens import MOVE_VOCAB, PAD_ID, VOCAB_SIZE

LAST_N = 8  # 直近 N 手の既定値。初期値、Issue #315


# {
#   "責務": {"Condition": "A/B の 1 条件（見る範囲と使う特徴）を表す"},
#   "フィールド": {
#     "name": "条件名",
#     "window": "見てよい直近の手数。None は全履歴、1 は現在盤面だけ",
#     "use_moves": "着手トークンを使うか（現在盤面だけは使わない）",
#     "use_clock": "時間の特徴を使うか",
#     "use_trace": "評価の特徴を使うか"
#   }
# }
@dataclass(frozen=True)
class Condition:
    name: str
    window: Optional[int]
    use_moves: bool
    use_clock: bool
    use_trace: bool


CONDITIONS: Dict[str, Condition] = {
    "position_only": Condition("position_only", 1, False, False, False),
    "last_n": Condition("last_n", LAST_N, True, False, False),
    "full": Condition("full", None, True, False, False),
    "full_clock": Condition("full_clock", None, True, True, False),
    "full_trace": Condition("full_trace", None, True, False, True),
}


# {
#   "責務": {"condition": "条件名から Condition を取る"},
#   "処理": ["CONDITIONS から探す", "無ければ例外にする（既定の条件へ黙って落とさない）"],
#   "引数": {"name": "条件名"},
#   "戻り値": {"condition": "Condition"},
#   "エラー": {"ValueError": "未知の条件名"}
# }
def condition(name: str) -> Condition:
    if name not in CONDITIONS:
        raise ValueError(f"未知の条件です: {name}（{tuple(CONDITIONS)}）")
    return CONDITIONS[name]


# {
#   "責務": {"make_spec": "盤面の次元から SequenceSpec を作る"},
#   "処理": ["語彙・方策次元・連続特徴の次元を入れる", "大きさは引数の既定値を使う"],
#   "引数": {"board_dim": "盤面の次元", "width": "埋め込み幅", "depth": "層数", "heads": "注意ヘッド数", "max_len": "最大系列長"},
#   "戻り値": {"spec": "SequenceSpec"}
# }
def make_spec(board_dim: int, width: int = 64, depth: int = 2, heads: int = 4, max_len: int = 512) -> SequenceSpec:
    return SequenceSpec(
        vocab=VOCAB_SIZE,
        policy_dim=MOVE_VOCAB,
        extra_dim=extra_dim(board_dim),
        width=width,
        depth=depth,
        heads=heads,
        max_len=max_len,
    )


# {
#   "責務": {"build_samples": "対局記録から学習用の位置列を作る（履歴の欠落を混ぜる）"},
#   "処理": ["各対局を条件の特徴で位置列にする", "確率 dropout_p で、ランダムな局面から始まる切り出しも加える（履歴欠落の augmentation）"],
#   "引数": {"records": "validate_record 済みの対局記録の列", "cond": "Condition", "rng": "乱数", "dropout_p": "切り出しを加える確率"},
#   "戻り値": {"samples": "encode_positions の結果の列"}
# }
def build_samples(records: Sequence[Dict[str, Any]], cond: Condition, rng: random.Random, dropout_p: float) -> List[Dict[str, Any]]:
    samples = []
    for record in records:
        samples.append(encode_positions(record, cond.use_clock, cond.use_trace))
        n = len(record["moves"])
        if n > 0 and rng.random() < dropout_p:
            k = rng.randint(0, n - 1)
            samples.append(encode_positions(truncate_record(record, k), cond.use_clock, cond.use_trace))
    return samples


# {
#   "責務": {"collate": "位置列の束を、右詰めのテンソルにする"},
#   "処理": ["最長に合わせて右側を PAD と無視用の -1 で埋める", "条件が着手を使わない時は着手トークンを PAD にする", "有効な位置の印を作る"],
#   "引数": {"samples": "encode_positions の結果の列", "cond": "Condition", "device": "Device の torch_device"},
#   "戻り値": {"batch": "tokens・extra・policy_target・value_target・valid の辞書（テンソル）"}
# }
def collate(samples: Sequence[Dict[str, Any]], cond: Condition, device: Any) -> Dict[str, Any]:
    t = max(len(s["tokens"]) for s in samples)
    n = len(samples)
    dim = samples[0]["extra"].shape[1]
    tokens = np.full((n, t), PAD_ID, dtype=np.int64)
    extra = np.zeros((n, t, dim), dtype=np.float32)
    policy = np.full((n, t), -1, dtype=np.int64)
    value = np.zeros((n, t), dtype=np.float32)
    valid = np.zeros((n, t), dtype=np.float32)
    has_legal = all("legal" in s for s in samples)
    k_max = max((len(row) for s in samples for row in s["legal"]), default=1) if has_legal else 1
    k_max = max(k_max, 1)
    legal_idx = np.zeros((n, t, k_max), dtype=np.int64)
    legal_mask = np.zeros((n, t, k_max), dtype=bool)
    legal_target = np.full((n, t), -1, dtype=np.int64)
    legal_soft = np.zeros((n, t, k_max), dtype=np.float32)
    for i, s in enumerate(samples):
        length = len(s["tokens"])
        if cond.use_moves:
            tokens[i, :length] = s["tokens"]
        extra[i, :length] = s["extra"]
        policy[i, :length] = s["policy_target"]
        value[i, :length] = s["value_target"]
        valid[i, :length] = 1.0
        if has_legal:
            legal_target[i, :length] = s["legal_target"]
            for j, row in enumerate(s["legal"]):
                legal_idx[i, j, : len(row)] = row
                legal_mask[i, j, : len(row)] = True
                legal_soft[i, j, : len(row)] = s["legal_soft"][j]
    out = {
        "tokens": torch.as_tensor(tokens, device=device),
        "extra": torch.as_tensor(extra, device=device),
        "policy_target": torch.as_tensor(policy, device=device),
        "value_target": torch.as_tensor(value, device=device),
        "valid": torch.as_tensor(valid, device=device),
    }
    if has_legal:
        out["legal_idx"] = torch.as_tensor(legal_idx, device=device)
        out["legal_mask"] = torch.as_tensor(legal_mask, device=device)
        out["legal_target"] = torch.as_tensor(legal_target, device=device)
        out["legal_soft"] = torch.as_tensor(legal_soft, device=device)
    return out


# {
#   "責務": {"forward_batch": "バッチを因果マスク付きでモデルに通す"},
#   "処理": ["条件の窓から因果マスクを作る", "モデルを通して方策ロジットと価値を得る"],
#   "引数": {"model": "CausalSequencePV", "batch": "collate の結果", "cond": "Condition"},
#   "戻り値": {"logits": "(N, T, MOVE_VOCAB)", "value": "(N, T)"}
# }
def forward_batch(model: Any, batch: Dict[str, Any], cond: Condition) -> Tuple[Any, Any]:
    t = batch["tokens"].shape[1]
    allowed = causal_mask(t, cond.window, device=batch["tokens"].device)
    return model(batch["tokens"], batch["extra"], allowed)


# {
#   "責務": {"legal_logits": "全着手のロジットから、各局面の合法手だけを取り出す（合法手以外は -1e9）"},
#   "処理": ["batch の合法手 ID でロジットを集める", "パディングの位置を -1e9 にする"],
#   "引数": {"logits": "(N, T, MOVE_VOCAB)", "batch": "collate の結果（legal_idx と legal_mask を含む）"},
#   "戻り値": {"grouped": "(N, T, K) の合法手ごとのロジット"}
# }
def legal_logits(logits: Any, batch: Dict[str, Any]) -> Any:
    grouped = torch.gather(logits, -1, batch["legal_idx"])
    return grouped.masked_fill(~batch["legal_mask"], -1e9)


# {
#   "責務": {"losses": "方策の交差エントロピーと価値の二乗誤差を返す（方策は合法手の中で softmax する）"},
#   "処理": ["合法手の情報があれば、合法手だけの softmax で方策を学習する", "無ければ全着手で学習する", "価値は有効な位置で平均する"],
#   "引数": {"logits": "(N, T, MOVE_VOCAB)", "value": "(N, T)", "batch": "collate の結果"},
#   "戻り値": {"policy_loss": "方策の損失", "value_loss": "価値の損失"}
# }
def losses(logits: Any, value: Any, batch: Dict[str, Any]) -> Tuple[Any, Any]:
    if "legal_soft" in batch:
        grouped = legal_logits(logits, batch)
        logp = F.log_softmax(grouped, dim=-1)
        per_position = -(batch["legal_soft"] * logp).sum(dim=-1)
        keep = batch["legal_target"] >= 0
        policy_loss = per_position[keep].mean()
    else:
        policy_loss = F.cross_entropy(logits.reshape(-1, MOVE_VOCAB), batch["policy_target"].reshape(-1), ignore_index=-1)
    mask = batch["valid"]
    value_loss = (((value - batch["value_target"]) ** 2) * mask).sum() / mask.sum().clamp(min=1.0)
    return policy_loss, value_loss


# {
#   "責務": {"train": "対局記録でモデルを学習する（条件・設定・デバイスを指定）"},
#   "処理": [
#     "デバイスを学習器の選択で決める（GPU があれば GPU、無ければ CPU）",
#     "各エポックで位置列を作り、バッチごとに方策と価値の損失を足して更新する",
#     "value_weight が 0 なら価値の損失を使わない（自己教師あり事前学習）"
#   ],
#   "引数": {
#     "records": "validate_record 済みの対局記録",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "epochs": "エポック数。初期値、Issue #315",
#     "lr": "学習率。初期値、Issue #315",
#     "batch_size": "バッチの局数。初期値、Issue #315",
#     "seed": "乱数の seed",
#     "device": "Device。None なら auto",
#     "dropout_p": "履歴欠落の augmentation の確率。初期値、Issue #315",
#     "value_weight": "価値の損失の重み。初期値、Issue #315",
#     "init_state": "最初に読み込む state_dict。None なら初期化から"
#   },
#   "戻り値": {"model": "学習後のモデル", "history": "エポックごとの損失の辞書の列", "device": "使ったデバイス名"},
#   "エラー": {"ValueError": "記録が空、または系列長が max_len を超える"}
# }
def train(
    records: Sequence[Dict[str, Any]],
    cond: Condition,
    spec: SequenceSpec,
    *,
    epochs: int = 2,
    lr: float = 1e-3,
    batch_size: int = 16,
    seed: int = 0,
    device: Optional[Device] = None,
    dropout_p: float = 0.2,
    value_weight: float = 0.5,
    init_state: Optional[Dict[str, Any]] = None,
) -> Tuple[Any, List[Dict[str, float]], str]:
    if not records:
        raise ValueError("学習する対局記録がありません")
    dev = device if device is not None else resolve_device()
    torch.manual_seed(seed)
    rng = random.Random(seed)
    model = build_sequence_model(spec).to(dev.torch_device)
    if init_state is not None:
        model.load_state_dict(init_state)
    optimizer = torch.optim.AdamW(model.parameters(), lr=lr)
    history: List[Dict[str, float]] = []
    model.train()
    for epoch in range(epochs):
        samples = build_samples(records, cond, rng, dropout_p)
        rng.shuffle(samples)
        total_p, total_v, count = 0.0, 0.0, 0
        for start in range(0, len(samples), batch_size):
            batch = collate(samples[start:start + batch_size], cond, dev.torch_device)
            if batch["tokens"].shape[1] > spec.max_len:
                raise ValueError(f"系列長 {batch['tokens'].shape[1]} が max_len {spec.max_len} を超えています")
            logits, value = forward_batch(model, batch, cond)
            policy_loss, value_loss = losses(logits, value, batch)
            loss = policy_loss + value_weight * value_loss
            optimizer.zero_grad()
            loss.backward()
            optimizer.step()
            total_p += float(policy_loss.detach())
            total_v += float(value_loss.detach())
            count += 1
        history.append({"epoch": float(epoch), "policy_loss": total_p / count, "value_loss": total_v / count})
    return model, history, dev.name


# {
#   "責務": {"evaluate": "対局記録でモデルの次の着手の一致率・対数損失・価値の誤差を測る（履歴全体で評価）"},
#   "処理": ["位置列を作り、勾配なしで通す", "方策の一致率（最上位の着手が次の手と同じ）と平均の負の対数尤度を出す", "価値の二乗誤差を出す"],
#   "引数": {"model": "学習済みモデル", "records": "validate_record 済みの対局記録", "cond": "Condition", "device": "Device"},
#   "戻り値": {"metrics": "top1・nll・value_mse・positions の辞書"}
# }
def evaluate(model: Any, records: Sequence[Dict[str, Any]], cond: Condition, device: Device) -> Dict[str, float]:
    samples = [encode_positions(r, cond.use_clock, cond.use_trace) for r in records]
    batch = collate(samples, cond, device.torch_device)
    model.eval()
    with torch.no_grad():
        logits, value = forward_batch(model, batch, cond)
        target = batch["policy_target"]
        mask = target >= 0
        count = int(mask.sum())
        if count == 0:
            raise ValueError("評価できる着手がありません")
        top1_all = (logits.argmax(dim=-1) == target)[mask].float().mean()
        nll_all = F.cross_entropy(logits[mask], target[mask])
        value_mse = (((value - batch["value_target"]) ** 2) * batch["valid"]).sum() / batch["valid"].sum()
        out = {"top1_all": float(top1_all), "nll_all": float(nll_all), "value_mse": float(value_mse), "positions": float(count)}
        if "legal_idx" in batch:
            grouped = legal_logits(logits, batch)
            lt = batch["legal_target"]
            lmask = lt >= 0
            out["top1"] = float((grouped.argmax(dim=-1) == lt)[lmask].float().mean())
            out["nll"] = float(F.cross_entropy(grouped[lmask], lt[lmask]))
        else:
            out["top1"] = out["top1_all"]
            out["nll"] = out["nll_all"]
    return out


# {
#   "責務": {"pretrain_own": "自分の対局だけで、次の着手の予測による事前学習をする（自己教師あり）"},
#   "処理": ["自分の AI が参加した対局だけを選ぶ（他 AI の棋譜は与えない）", "価値の損失を使わずに train する"],
#   "引数": {"self_id": "自分の AI ID", "rows": "validate_record 済みの対局記録の列（全 AI 分でもよい）", "cond": "Condition", "spec": "SequenceSpec", "epochs": "エポック数", "seed": "乱数 seed", "device": "Device"},
#   "戻り値": {"model": "事前学習後のモデル", "history": "損失の履歴", "device": "使ったデバイス名"},
#   "エラー": {"ValueError": "自分の対局が 1 局も無い"}
# }
def pretrain_own(
    self_id: str,
    rows: Sequence[Dict[str, Any]],
    cond: Condition,
    spec: SequenceSpec,
    *,
    epochs: int = 2,
    seed: int = 0,
    device: Optional[Device] = None,
) -> Tuple[Any, List[Dict[str, float]], str]:
    own = own_league_records(list(rows), self_id)
    if not own:
        raise ValueError("自分の対局が無いため、事前学習できません")
    return train(own, cond, spec, epochs=epochs, seed=seed, device=device, value_weight=0.0)


# {
#   "責務": {"save_checkpoint": "学習済みの重みと大きさ・条件を 1 つのファイルに保存し、その SHA-256 を返す"},
#   "処理": ["state・SequenceSpec・条件名を辞書にして保存する", "保存したファイルの SHA-256 を計算する"],
#   "引数": {"path": "保存先", "state": "state_dict", "spec": "SequenceSpec", "cond": "Condition"},
#   "戻り値": {"sha256": "sha256:＋小文字 16 進 64 桁"}
# }
def save_checkpoint(path: Path, state: Dict[str, Any], spec: SequenceSpec, cond: Condition) -> str:
    cpu_state = {k: v.detach().cpu() for k, v in state.items()}
    torch.save({"state": cpu_state, "spec": spec.to_dict(), "condition": cond.name}, path)
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    return "sha256:" + digest


# {
#   "責務": {"load_checkpoint": "保存したチェックポイントを読み、重み・大きさ・条件名を返す"},
#   "処理": ["torch で読み込む（重みだけ）", "大きさを SequenceSpec に戻す"],
#   "引数": {"path": "チェックポイントのパス"},
#   "戻り値": {"state": "state_dict", "spec": "SequenceSpec", "condition": "条件名"}
# }
def load_checkpoint(path: Path) -> Tuple[Dict[str, Any], SequenceSpec, str]:
    data = torch.load(path, map_location="cpu", weights_only=True)
    return data["state"], SequenceSpec(**data["spec"]), data["condition"]

