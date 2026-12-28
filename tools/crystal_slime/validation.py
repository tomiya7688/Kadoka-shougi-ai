"""泉のクリスタルスライムのオフライン検証（方策の上位率・価値の較正）。

設計: doc/ai/CRYSTAL_SLIME_V0.md の「オフライン検証」。学習に使わない局面（held-out）だけで測る。
対局による昇格判定は含まない（リーグ・固定相手の対局は後続。#397）。
実行: PYTHONPATH=tools python3 -m crystal_slime.validation --ckpt 保存先 --data 検証データ [--train-data 学習データ] [--out 記録]
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any, Dict, List, Mapping, Optional, Sequence

import torch

from .action import action_index
from .checkpoint import load_checkpoint
from .features import encode_sfen
from .model import CrystalNet
from .train import RESULT_INDEX, dataset_digest, load_samples, validate_sample

# 上位率を測る順位の既定値。仮の値、#397
DEFAULT_KS: tuple[int, ...] = (1, 3, 5)
# 価値の較正を測る区間の数。仮の値、#397
DEFAULT_BINS = 10
VALIDATION_SCHEMA = "crystal_offline_validation_v1"


# {
#   "責務": {"target_usi": "教師分布で最も確率の高い手を選ぶ"},
#   "処理": [
#     "合法手の並び順に見て、教師分布の値が最大の手を返す",
#     "同点は合法手の並び順で先頭を選ぶ（決定的）"
#   ],
#   "引数": {"sample": "学習データの 1 件（validate_sample 済み）"},
#   "戻り値": {"usi": "教師の最善手の USI"}
# }
def target_usi(sample: Mapping[str, Any]) -> str:
    policy = sample["policy"]
    return max((u for u in sample["legal"] if u in policy), key=lambda u: policy[u])


# {
#   "責務": {"ranked_legal": "合法手をモデルの方策の降順に並べる"},
#   "処理": [
#     "方策のロジットを合法手の番号で取り出す",
#     "降順に安定ソートし、同点は合法手の並び順を保つ"
#   ],
#   "引数": {"model": "CrystalNet", "sample": "学習データの 1 件"},
#   "戻り値": {"usis": "方策の降順に並べた合法手の USI の列"}
# }
def ranked_legal(model: CrystalNet, sample: Mapping[str, Any]) -> List[str]:
    legal = list(sample["legal"])
    indices = torch.tensor([action_index(u) for u in legal], dtype=torch.long)
    x = torch.from_numpy(encode_sfen(sample["sfen"])).unsqueeze(0)
    with torch.no_grad():
        policy_logits, _ = model(x)
        scores = policy_logits[0].index_select(0, indices)
    order = torch.argsort(scores, descending=True, stable=True).tolist()
    return [legal[i] for i in order]


# {
#   "責務": {"policy_topk": "教師の最善手がモデルの上位 k 手に入る割合を測る"},
#   "処理": [
#     "各件を検査し、方策の降順に並べた合法手を求める",
#     "教師の最善手の順位が k 以内なら的中とし、k ごとに割合を出す"
#   ],
#   "引数": {"model": "CrystalNet", "samples": "検証データの辞書の列", "ks": "順位の一覧"},
#   "戻り値": {"metrics": "k ごとの的中率（キーは top1 などの文字列）と件数"}
# }
def policy_topk(model: CrystalNet, samples: Sequence[Dict[str, Any]], ks: Sequence[int] = DEFAULT_KS) -> Dict[str, Any]:
    if not samples:
        raise ValueError("検証データが空です")
    if any(k < 1 for k in ks):
        raise ValueError("順位は 1 以上にします")
    hits = {k: 0 for k in ks}
    for sample in samples:
        validate_sample(sample)
        best = target_usi(sample)
        rank = ranked_legal(model, sample).index(best)
        for k in ks:
            if rank < k:
                hits[k] += 1
    n = len(samples)
    metrics: Dict[str, Any] = {f"top{k}": hits[k] / n for k in ks}
    metrics["count"] = n
    return metrics


# {
#   "責務": {"value_calibration": "勝・分・負の確信度と実際の的中率のずれ（ECE）を測る"},
#   "処理": [
#     "各件の WDL を softmax で確率にし、最大の確率を確信度、その種類の一致を的中とする",
#     "確信度を等幅の区間に分け、区間ごとの的中率と平均確信度の差を重みつきで足す"
#   ],
#   "引数": {"model": "CrystalNet", "samples": "検証データの辞書の列", "bins": "区間の数"},
#   "戻り値": {"metrics": "ece・区間ごとの件数と的中率・件数"}
# }
def value_calibration(model: CrystalNet, samples: Sequence[Dict[str, Any]], bins: int = DEFAULT_BINS) -> Dict[str, Any]:
    if not samples:
        raise ValueError("検証データが空です")
    if bins < 1:
        raise ValueError("区間の数は 1 以上にします")
    conf: List[float] = []
    correct: List[bool] = []
    for sample in samples:
        validate_sample(sample)
        x = torch.from_numpy(encode_sfen(sample["sfen"])).unsqueeze(0)
        with torch.no_grad():
            _, wdl_logits = model(x)
            probs = torch.softmax(wdl_logits[0], dim=0)
        top = int(torch.argmax(probs).item())
        conf.append(float(probs[top].item()))
        correct.append(top == RESULT_INDEX[sample["result"]])
    n = len(samples)
    buckets: List[Dict[str, Any]] = []
    ece = 0.0
    for b in range(bins):
        lo, hi = b / bins, (b + 1) / bins
        # 最後の区間は 1.0 を含む
        members = [i for i, c in enumerate(conf) if lo <= c < hi or (b == bins - 1 and c == 1.0)]
        if not members:
            buckets.append({"lo": lo, "hi": hi, "count": 0, "accuracy": None, "confidence": None})
            continue
        acc = sum(correct[i] for i in members) / len(members)
        mean_conf = sum(conf[i] for i in members) / len(members)
        ece += len(members) / n * abs(acc - mean_conf)
        buckets.append({"lo": lo, "hi": hi, "count": len(members), "accuracy": acc, "confidence": mean_conf})
    return {"ece": ece, "count": n, "bins": buckets}


# {
#   "責務": {"check_heldout": "検証データと学習データに同じ局面が無いことを確かめる"},
#   "処理": ["学習データの SFEN の集合を作り、検証データの SFEN が含まれれば ValueError にする"],
#   "引数": {"valid": "検証データの辞書の列", "train": "学習データの辞書の列"},
#   "戻り値": {"ok": "重なりが無ければ True"}
# }
def check_heldout(valid: Sequence[Dict[str, Any]], train: Sequence[Dict[str, Any]]) -> bool:
    train_sfens = {s["sfen"] for s in train}
    overlap = [s["sfen"] for s in valid if s["sfen"] in train_sfens]
    if overlap:
        raise ValueError(f"検証データに学習データと同じ局面があります（{len(overlap)} 件）")
    return True


# {
#   "責務": {"run_validation": "保存済みのチェックポイントをオフラインで検証し、系譜付きの記録を返す"},
#   "処理": [
#     "チェックポイントを系譜の検査つきで読む",
#     "学習データが渡されれば held-out の重なりを確かめる",
#     "上位率と価値の較正を測り、検証データの SHA-256 と重みの SHA-256 を記録する",
#     "昇格判定は含めず、その旨を記録に書く"
#   ],
#   "引数": {
#     "ckpt_dir": "保存先のディレクトリ",
#     "valid": "検証データの辞書の列",
#     "train": "学習データの辞書の列（省略可）",
#     "ks": "上位率の順位",
#     "bins": "較正の区間数"
#   },
#   "戻り値": {"record": "検証の記録の辞書（schema・系譜・指標・昇格判定の状態）"}
# }
def run_validation(
    ckpt_dir: Path,
    valid: Sequence[Dict[str, Any]],
    train: Optional[Sequence[Dict[str, Any]]] = None,
    ks: Sequence[int] = DEFAULT_KS,
    bins: int = DEFAULT_BINS,
) -> Dict[str, Any]:
    model, manifest = load_checkpoint(ckpt_dir)
    model.eval()
    if train is not None:
        check_heldout(valid, train)
    return {
        "schema": VALIDATION_SCHEMA,
        "model_id": manifest["model_id"],
        "weights_sha256": manifest["weights_sha256"],
        "feature_schema": manifest["feature_schema"],
        "action_schema": manifest["action_schema"],
        "validation_sha256": dataset_digest(valid),
        "policy": policy_topk(model, valid, ks),
        "value": value_calibration(model, valid, bins),
        "promotion": "未判定（固定相手の対局・リーグは後続。#397）",
    }


# {
#   "責務": {"main": "コマンドラインからオフライン検証を実行する"},
#   "処理": [
#     "引数を読み、検証データと（任意で）学習データを読む",
#     "run_validation の記録を JSON として標準出力、または --out のファイルに書く"
#   ],
#   "引数": {"argv": "コマンドライン引数（省略時は実際の引数）"},
#   "戻り値": {"code": "終了コード（成功なら 0）"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="泉のクリスタルスライムのオフライン検証")
    parser.add_argument("--ckpt", required=True, type=Path)
    parser.add_argument("--data", required=True, type=Path, help="検証データ（JSON Lines）")
    parser.add_argument("--train-data", type=Path, default=None, help="学習データ（held-out の重なりを確かめる）")
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args(argv)
    valid = load_samples(args.data)
    train = load_samples(args.train_data) if args.train_data else None
    record = run_validation(args.ckpt, valid, train)
    text = json.dumps(record, ensure_ascii=False, indent=2, sort_keys=True)
    if args.out:
        args.out.write_text(text + "\n", encoding="utf-8")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
