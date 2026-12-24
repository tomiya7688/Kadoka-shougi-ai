"""魔女ヒヒル（Issue #402）の評価部品: 長距離課題セット・Raw/Integrated/Full の記録・比較名・遅延計測。

学習や対局の結果は含まない。Rating の算出は #397-#401 の共有評価に依存するため、この版は値を受け取って整理するだけにする。
長距離課題の局面（SFEN）は仕様が未確定のため、この版では課題の型と採点だけを置く。
"""

from __future__ import annotations

import time
from dataclasses import dataclass
from typing import Dict, Mapping, Optional, Sequence, Tuple

import torch
from torch import nn

from .hybrid_models import HybridSpec

# 長距離課題セットの分類（Issue #402 の Long-range challenge suite）
LONG_RANGE_CATEGORIES = (
    "long_line",
    "discovered_attack",
    "distant_defender",
    "opposite_wing",
    "distant_king_escape",
    "hand_piece_remote",
    "multi_front",
)
# 評価の段階（Issue #402 の Raw / Integrated / Full）
EVAL_LEVELS = ("raw", "integrated", "full")
# 比較用 ablation の参加者名と、それに対応する HybridSpec.mode（Issue #402 の ablation participants）
ABLATION_MODES = {
    "hihiru_cnn_only_v1": "cnn_only",
    "hihiru_attention_only_v1": "attention_only",
    "hihiru_hybrid_v1": "hybrid",
}


# {
#   "責務": {"LongRangeCase": "長距離課題 1 問（局面・分類・正解の手）を表す"},
#   "フィールド": {
#     "case_id": "課題の一意な名前",
#     "category": "LONG_RANGE_CATEGORIES の一つ",
#     "sfen": "局面（SFEN 文字列）。局面の仕様は未確定のため、検査は空でないことだけ",
#     "expected_moves": "正解とみなす指し手の列（USI 表記）"
#   },
#   "補足": ["局面の具体的な内容は Issue #402 の仕様待ち。この版では型と採点だけを置く"]
# }
@dataclass(frozen=True)
class LongRangeCase:
    case_id: str
    category: str
    sfen: str
    expected_moves: Tuple[str, ...]

    # {
    #   "責務": {"__post_init__": "課題の項目が空でなく、分類が列挙内かを検査する"},
    #   "処理": ["case_id と sfen が空でないか確かめる", "category が LONG_RANGE_CATEGORIES にあるか確かめる", "expected_moves が 1 つ以上の文字列か確かめる"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "空の項目、未知の分類、正解の手が無い場合"}
    # }
    def __post_init__(self) -> None:
        if not self.case_id or not self.sfen:
            raise ValueError("case_id と sfen は空にできません")
        if self.category not in LONG_RANGE_CATEGORIES:
            raise ValueError(f"category は {LONG_RANGE_CATEGORIES} のいずれかです: {self.category}")
        if not self.expected_moves or not all(isinstance(m, str) and m for m in self.expected_moves):
            raise ValueError("expected_moves は 1 つ以上の空でない文字列にします")


# {
#   "責務": {"score_long_range": "長距離課題の正答率を全体と分類ごとに求める"},
#   "処理": ["case_id の重複と空の課題列を検査する", "各課題について answers の指し手が正解の列にあるかを見る", "答えの無い課題は不正解として数える", "全体と分類ごとの正答率を作る"],
#   "引数": {"cases": "LongRangeCase の列", "answers": "case_id から指し手（USI）への対応"},
#   "戻り値": {"scores": "キー total と、課題がある分類ごとの正答率（0 から 1）"},
#   "エラー": {"ValueError": "課題が空、case_id が重複、同じ課題の検査に失敗した場合"}
# }
def score_long_range(cases: Sequence[LongRangeCase], answers: Mapping[str, str]) -> Dict[str, float]:
    if not cases:
        raise ValueError("長距離課題が空です")
    ids = [c.case_id for c in cases]
    if len(set(ids)) != len(ids):
        raise ValueError("case_id が重複しています")
    hits: Dict[str, int] = {}
    totals: Dict[str, int] = {}
    solved = 0
    for case in cases:
        ok = answers.get(case.case_id) in case.expected_moves
        solved += int(ok)
        totals[case.category] = totals.get(case.category, 0) + 1
        hits[case.category] = hits.get(case.category, 0) + int(ok)
    scores = {"total": solved / len(cases)}
    for category, total in totals.items():
        scores[category] = hits[category] / total
    return scores


# {
#   "責務": {"long_range_delta": "2 つの採点の差（a - b）を、両方にあるキーごとに求める（Hybrid と CNN のみの比較など）"},
#   "処理": ["両方の採点のキーが同じかを確かめる", "キーごとに a - b を求める"],
#   "引数": {"scores_a": "score_long_range の戻り値（比較の対象）", "scores_b": "score_long_range の戻り値（基準）"},
#   "戻り値": {"delta": "キーごとの差。正なら a が基準より良い"},
#   "エラー": {"ValueError": "キーの集合が一致しない場合"}
# }
def long_range_delta(scores_a: Mapping[str, float], scores_b: Mapping[str, float]) -> Dict[str, float]:
    if set(scores_a) != set(scores_b):
        raise ValueError(f"採点のキーが一致しません: {sorted(scores_a)} と {sorted(scores_b)}")
    return {key: float(scores_a[key]) - float(scores_b[key]) for key in scores_a}


# {
#   "責務": {"RatingRecord": "モデル 1 つの、評価段階ごとの Rating の記録を表す（Rating は共有評価の値を受け取るだけ）"},
#   "フィールド": {
#     "model_name": "モデルの名前（例: hihiru_hybrid_v1）",
#     "level": "EVAL_LEVELS の一つ（raw・integrated・full）",
#     "rating": "測定した Rating。未測定は None（仮の値を入れない）（#402）",
#     "time_control": "持ち時間の条件。full では必須",
#     "hardware": "計測した環境。full では必須"
#   }
# }
@dataclass(frozen=True)
class RatingRecord:
    model_name: str
    level: str
    rating: Optional[float]
    time_control: Optional[str] = None
    hardware: Optional[str] = None

    # {
    #   "責務": {"__post_init__": "段階の列挙と、full の必須条件を検査する"},
    #   "処理": ["model_name が空でないか確かめる", "level が EVAL_LEVELS にあるか確かめる", "full なら time_control と hardware が空でないか確かめる"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "名前が空、段階が未知、full で持ち時間か環境が無い場合"}
    # }
    def __post_init__(self) -> None:
        if not self.model_name:
            raise ValueError("model_name は空にできません")
        if self.level not in EVAL_LEVELS:
            raise ValueError(f"level は {EVAL_LEVELS} のいずれかです: {self.level}")
        if self.level == "full" and (not self.time_control or not self.hardware):
            raise ValueError("full の Rating には time_control と hardware が必要です")


# {
#   "責務": {"ablation_spec": "比較用の参加者名から HybridSpec を作る（CNN のみ・Attention のみ・融合）"},
#   "処理": ["参加者名が ABLATION_MODES にあるか確かめる", "対応する mode で既定値の HybridSpec を作る"],
#   "引数": {"name": "hihiru_cnn_only_v1 など ABLATION_MODES のキー", "in_shape": "入力の面 (C, 9, 9)", "policy_dim": "方策の出力次元"},
#   "戻り値": {"spec": "HybridSpec（同 parameter 比較は未調整。#402 の sweep で確認）"},
#   "エラー": {"ValueError": "未知の参加者名、または HybridSpec の検査に失敗した場合"}
# }
def ablation_spec(name: str, in_shape: Tuple[int, int, int], policy_dim: int) -> HybridSpec:
    if name not in ABLATION_MODES:
        raise ValueError(f"未知の ablation 参加者です: {name}")
    return HybridSpec(in_shape=in_shape, policy_dim=policy_dim, mode=ABLATION_MODES[name])


# {
#   "責務": {"measure_latency": "推論の遅延（バッチごとの平均 ms と 1 秒あたりの局面数）を計測する"},
#   "処理": ["引数を検査する", "モデルを評価モードにして device へ移す", "warmup 回を計測せず実行する", "repeats 回の平均時間をバッチごとに求める"],
#   "引数": {
#     "model": "forward(x) を持つ nn.Module（入力は (N, C*9*9)）",
#     "in_shape": "入力の面 (C, 9, 9)",
#     "batch_sizes": "計測するバッチ数の列（正の整数）",
#     "repeats": "計測の回数（1 以上）",
#     "warmup": "計測前の空回し回数（0 以上）",
#     "device": "cpu または cuda（GPU の計測は GTX1080 の環境で行う。この環境では未実施）"
#   },
#   "戻り値": {"latency": "バッチ数をキーに {mean_ms: 平均ミリ秒, samples_per_s: 1 秒あたりの局面数}"},
#   "エラー": {"ValueError": "バッチ数・回数が範囲外の場合"},
#   "補足": ["CUDA の計測前後は同期する", "計測値は環境に依存するため、閾値はこの関数に入れない"]
# }
def measure_latency(
    model: nn.Module,
    in_shape: Tuple[int, int, int],
    batch_sizes: Sequence[int] = (1, 8, 32),
    repeats: int = 20,
    warmup: int = 3,
    device: str = "cpu",
) -> Dict[int, Dict[str, float]]:
    if not batch_sizes or any(b <= 0 for b in batch_sizes):
        raise ValueError("batch_sizes は 1 以上の整数の列にします")
    if repeats < 1 or warmup < 0:
        raise ValueError("repeats は 1 以上、warmup は 0 以上にします")
    model = model.to(device).eval()
    features = in_shape[0] * in_shape[1] * in_shape[2]
    result: Dict[int, Dict[str, float]] = {}
    with torch.no_grad():
        for batch in batch_sizes:
            x = torch.randn(batch, features, device=device)
            for _ in range(warmup):
                model(x)
            _sync(device)
            start = time.perf_counter()
            for _ in range(repeats):
                model(x)
            _sync(device)
            mean_s = (time.perf_counter() - start) / repeats
            result[batch] = {"mean_ms": mean_s * 1000.0, "samples_per_s": batch / mean_s}
    return result


# {
#   "責務": {"_sync": "非同期の計算（CUDA）が終わるまで待つ"},
#   "処理": ["device が cuda なら同期する"],
#   "引数": {"device": "cpu または cuda"},
#   "戻り値": []
# }
def _sync(device: str) -> None:
    if str(device).startswith("cuda"):
        torch.cuda.synchronize()
