"""泉のクリスタルスライムの学習（CrystalTrainer）。対局の結果と探索分布から方策・価値を学習する。

入力は JSON Lines の学習データ。GPU が無い環境では CPU で動く（小さな設定は試験用）。
実行: PYTHONPATH=tools python3 -m crystal_slime.train --data 学習データ --out 保存先 --model-id crystal_s_v1
"""

from __future__ import annotations

import argparse
import hashlib
import json
from dataclasses import asdict, dataclass
from pathlib import Path
from typing import Any, Dict, List, Optional, Sequence, Tuple

import numpy as np
import torch
from torch.nn import functional as F

from .action import POLICY_DIM, action_index
from .checkpoint import save_checkpoint
from .features import IN_CHANNELS, encode_sfen
from .model import CRYSTAL_SIZES, CrystalNet, build_model

# 出典ごとの損失の重み。自己対局を中心にし、外部棋譜は補助として使う。仮の値、#397
PROVENANCE_WEIGHT: Dict[str, float] = {"self_play": 1.0, "external": 0.5}
RESULT_INDEX: Dict[str, int] = {"win": 0, "draw": 1, "loss": 2}
MASK_FILL = -1e9  # 非合法手のロジットを消すための値（softmax で 0 になる）


# {
#   "責務": {"TrainConfig": "学習の設定を表す（すべての既定値は仮の値、#397）"},
#   "フィールド": {
#     "model_id": "記録に残すモデルの名前（例 crystal_s_v1）",
#     "width": "チャンネル数",
#     "depth": "残差ブロック数",
#     "seed": "乱数の種",
#     "epochs": "エポック数",
#     "batch_size": "バッチの大きさ、#397",
#     "lr": "学習率、#397",
#     "weight_decay": "重み減衰、#397",
#     "value_weight": "価値の損失の重み、#397"
#   },
#   "補足": ["学習率・バッチ・重みの値は実測後に調整する（#397）"]
# }
@dataclass(frozen=True)
class TrainConfig:
    model_id: str
    width: int
    depth: int
    seed: int
    epochs: int = 1  # 仮の値、#397
    batch_size: int = 32  # 仮の値、#397
    lr: float = 1e-3  # 仮の値、#397
    weight_decay: float = 1e-4  # 仮の値、#397
    value_weight: float = 1.0  # 仮の値、#397

    # {"責務": {"to_dict": "記録用の辞書にする"}, "処理": ["dataclass を辞書にする"], "引数": {}, "戻り値": {"record": "辞書"}}
    def to_dict(self) -> Dict[str, Any]:
        return asdict(self)


# {
#   "責務": {"config_for_size": "Crystal の名前から幅と深さを引いて TrainConfig を作る"},
#   "処理": ["CRYSTAL_SIZES に無い名前なら ValueError にする", "名前の幅と深さで TrainConfig を作る"],
#   "引数": {"model_id": "crystal_s_v1 などの名前", "seed": "乱数の種", "epochs": "エポック数"},
#   "戻り値": {"config": "TrainConfig"}
# }
def config_for_size(model_id: str, seed: int, epochs: int = 1) -> TrainConfig:
    if model_id not in CRYSTAL_SIZES:
        raise ValueError(f"未知の Crystal 名です: {model_id!r}")
    size = CRYSTAL_SIZES[model_id]
    return TrainConfig(model_id=model_id, width=size["width"], depth=size["depth"], seed=seed, epochs=epochs)


# {
#   "責務": {"validate_sample": "学習データ 1 件の形と値を検査する"},
#   "処理": [
#     "合法手は空でなく重複が無いことを確かめる",
#     "教師分布の鍵が合法手の部分集合で、値が 0 以上かつ合計が正であることを確かめる",
#     "結果と出典が既知の値であることを確かめる"
#   ],
#   "引数": {"sample": "学習データ 1 件の辞書"},
#   "戻り値": {"ok": "検査を通ったら True（失敗時は ValueError）"}
# }
def validate_sample(sample: Dict[str, Any]) -> bool:
    legal = sample.get("legal")
    if not legal:
        raise ValueError("学習データの合法手が空です")
    if len(set(legal)) != len(legal):
        raise ValueError("学習データの合法手に重複があります")
    policy = sample.get("policy", {})
    if not policy:
        raise ValueError("学習データの教師分布が空です")
    if any(p < 0 for p in policy.values()) or sum(policy.values()) <= 0:
        raise ValueError("学習データの教師分布は非負で合計が正にします")
    if not set(policy) <= set(legal):
        raise ValueError("教師分布に合法手以外の指し手があります")
    if sample.get("result") not in RESULT_INDEX:
        raise ValueError(f"未知の結果です: {sample.get('result')!r}")
    if sample.get("provenance") not in PROVENANCE_WEIGHT:
        raise ValueError(f"未知の出典です: {sample.get('provenance')!r}")
    return True


# {
#   "責務": {"encode_samples": "学習データを配列にまとめる"},
#   "処理": [
#     "各件を検査し、盤面を面にする",
#     "合法手のマスク・教師分布（合計 1）・結果の番号・出典の重みを配列に入れる"
#   ],
#   "引数": {"samples": "学習データの辞書の列"},
#   "戻り値": {"arrays": "(x, legal, target, result, weight) の組"}
# }
def encode_samples(samples: Sequence[Dict[str, Any]]) -> Tuple[np.ndarray, ...]:
    n = len(samples)
    x = np.zeros((n, IN_CHANNELS, 9, 9), dtype=np.float32)
    legal = np.zeros((n, POLICY_DIM), dtype=bool)
    target = np.zeros((n, POLICY_DIM), dtype=np.float32)
    result = np.zeros(n, dtype=np.int64)
    weight = np.zeros(n, dtype=np.float32)
    for i, sample in enumerate(samples):
        validate_sample(sample)
        x[i] = encode_sfen(sample["sfen"])
        for usi in sample["legal"]:
            legal[i, action_index(usi)] = True
        total = float(sum(sample["policy"].values()))
        for usi, p in sample["policy"].items():
            target[i, action_index(usi)] = p / total
        result[i] = RESULT_INDEX[sample["result"]]
        weight[i] = PROVENANCE_WEIGHT[sample["provenance"]]
    return x, legal, target, result, weight


# {
#   "責務": {"batch_loss": "バッチの損失（方策の交差エントロピーと WDL の交差エントロピーの重み付き平均）を求める"},
#   "処理": [
#     "非合法手のロジットを MASK_FILL にしてから log_softmax をとる",
#     "教師分布との交差エントロピーを方策の損失とする",
#     "WDL の交差エントロピーを価値の損失とする",
#     "出典の重みで平均する"
#   ],
#   "引数": {"model": "CrystalNet", "batch": "(x, legal, target, result, weight) の Tensor の組", "value_weight": "価値の損失の重み"},
#   "戻り値": {"loss": "スカラーの Tensor"}
# }
def batch_loss(model: CrystalNet, batch: Tuple[torch.Tensor, ...], value_weight: float) -> torch.Tensor:
    x, legal, target, result, weight = batch
    policy_logits, wdl_logits = model(x)
    log_probs = torch.log_softmax(policy_logits.masked_fill(~legal, MASK_FILL), dim=1)
    policy_loss = -(target * log_probs).sum(dim=1)
    value_loss = F.cross_entropy(wdl_logits, result, reduction="none")
    per_row = policy_loss + value_weight * value_loss
    return (per_row * weight).sum() / weight.sum()


# {
#   "責務": {"train": "学習データで CrystalNet を学習し、エポックごとの損失を返す"},
#   "処理": [
#     "種を固定してモデルと AdamW を作る",
#     "各エポックで学習データを種に応じて並べ替え、バッチごとに損失を最小化する",
#     "エポックの平均損失を履歴に入れる"
#   ],
#   "引数": {"config": "TrainConfig", "samples": "学習データの辞書の列"},
#   "戻り値": {"model": "学習後の CrystalNet", "history": "エポックごとの損失の列"}
# }
def train(config: TrainConfig, samples: Sequence[Dict[str, Any]]) -> Tuple[CrystalNet, List[Dict[str, Any]]]:
    if not samples:
        raise ValueError("学習データが空です")
    torch.manual_seed(config.seed)
    rng = np.random.default_rng(config.seed)
    arrays = encode_samples(samples)
    model = build_model(config.width, config.depth)
    optimizer = torch.optim.AdamW(model.parameters(), lr=config.lr, weight_decay=config.weight_decay)
    history: List[Dict[str, Any]] = []
    model.train()
    for epoch in range(config.epochs):
        order = rng.permutation(len(samples))
        total, steps = 0.0, 0
        for start in range(0, len(order), config.batch_size):
            idx = order[start : start + config.batch_size]
            batch = tuple(torch.from_numpy(a[idx]) for a in arrays)
            loss = batch_loss(model, batch, config.value_weight)
            optimizer.zero_grad(set_to_none=True)
            loss.backward()
            optimizer.step()
            total += float(loss.item())
            steps += 1
        history.append({"epoch": epoch, "loss": total / steps})
    model.eval()
    return model, history


# {
#   "責務": {"dataset_digest": "学習データの内容から SHA-256 を作る（系譜の記録用）"},
#   "処理": ["キーを並べた JSON 文字列の UTF-8 を SHA-256 にする"],
#   "引数": {"samples": "学習データの辞書の列"},
#   "戻り値": {"digest": "16 進の SHA-256"}
# }
def dataset_digest(samples: Sequence[Dict[str, Any]]) -> str:
    text = json.dumps(list(samples), sort_keys=True, ensure_ascii=False, separators=(",", ":"))
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"load_samples": "JSON Lines の学習データを読む"},
#   "処理": ["空行を飛ばし、各行を JSON として読む", "失敗したら行番号を付けて ValueError にする"],
#   "引数": {"path": "学習データのパス"},
#   "戻り値": {"samples": "辞書の列"}
# }
def load_samples(path: Path) -> List[Dict[str, Any]]:
    samples: List[Dict[str, Any]] = []
    with Path(path).open(encoding="utf-8") as f:
        for lineno, line in enumerate(f, start=1):
            if not line.strip():
                continue
            try:
                samples.append(json.loads(line))
            except json.JSONDecodeError as exc:
                raise ValueError(f"学習データの {lineno} 行目が JSON ではありません") from exc
    return samples


# {
#   "責務": {"run_training": "学習して系譜付きのチェックポイントを保存する"},
#   "処理": [
#     "混合の記録があれば、学習データが記録と一致するか確かめる（一致しなければ ValueError）",
#     "train で学習する",
#     "学習データの SHA-256・設定・混合の記録を付けて save_checkpoint で保存する"
#   ],
#   "引数": {
#     "config": "TrainConfig",
#     "samples": "学習データの辞書の列",
#     "out_dir": "保存先",
#     "mixture": "混合の記録の辞書（省略可）"
#   },
#   "戻り値": {"manifest": "保存した manifest の辞書"}
# }
def run_training(
    config: TrainConfig,
    samples: Sequence[Dict[str, Any]],
    out_dir: Path,
    mixture: Optional[Dict[str, Any]] = None,
) -> Dict[str, Any]:
    if mixture is not None:
        # 循環 import を避けるため、使う時だけ読む
        from .mixture import verify_mixture

        verify_mixture(mixture, samples)
    model, history = train(config, samples)
    return save_checkpoint(
        model,
        model_id=config.model_id,
        config=config.to_dict(),
        dataset_sha256=dataset_digest(samples),
        history=history,
        out_dir=out_dir,
        mixture=mixture,
    )


# {
#   "責務": {"main": "コマンドラインから学習を実行する"},
#   "処理": [
#     "引数を読み、学習データを読む",
#     "--mixture があれば混合の記録を読み、run_training で学習データと照合して学習する"
#   ],
#   "引数": {"argv": "コマンドライン引数（省略時は実際の引数）"},
#   "戻り値": {"code": "終了コード（成功なら 0）"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="泉のクリスタルスライムの学習")
    parser.add_argument("--data", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--model-id", required=True, choices=sorted(CRYSTAL_SIZES))
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--epochs", type=int, default=1)  # 仮の値、#397
    parser.add_argument("--mixture", type=Path, default=None, help="混合の記録（JSON）。学習データと照合する")
    args = parser.parse_args(argv)
    config = config_for_size(args.model_id, seed=args.seed, epochs=args.epochs)
    mixture = json.loads(args.mixture.read_text(encoding="utf-8")) if args.mixture else None
    manifest = run_training(config, load_samples(args.data), args.out, mixture=mixture)
    print(json.dumps({"weights_sha256": manifest["weights_sha256"]}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
