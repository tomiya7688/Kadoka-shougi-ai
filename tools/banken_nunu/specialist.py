#!/usr/bin/env python3
"""番犬ヌーヌーの SpecialistModel の学習の準備と結果の記録（標準ライブラリのみ、#202 の分割 5）。

専門 Dataset（TerritoryRecipe）の対局から、逸脱の分類ごとの重みをつけた学習データを作り、
学習器（caller が注入する関数）で成果物を書き出し、その sha256 と学習設定の hash を記録します。
実際の学習器（GPU の学習）は既存の学習の仕組みを使い、この部品はそれを呼ぶ口だけを持ちます。
重みは、リーグ対局の（勝ち数, 対局数）から `tune_bucket_weights` で自動調整できます（数値の自動調整の入口）。
"""

from __future__ import annotations

import dataclasses
import hashlib
import math
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from territory_dataset import DEVIATION_BUCKETS, Provenance, TerritoryRecipe, config_hash

# 学習データの区分。逸脱していない対局は route とする。
ROUTE_BUCKET = "route"
TRAINING_BUCKETS = (ROUTE_BUCKET,) + DEVIATION_BUCKETS
# 重みの調整の範囲と 1 回の調整幅。仮の値: #202（実測後に定義）。
BUCKET_WEIGHT_BOUNDS = (0.1, 4.0)
BUCKET_WEIGHT_STEP = 0.1


# SpecialistModel の学習設定。学習と重みの数値をまとめて保持する。
# {
#   "責務": {"SpecialistConfig": "学習率・反復数・バッチ・区分ごとの重みを保持する"},
#   "フィールド": {
#     "learning_rate": "学習率（0 より大きい有限値）",
#     "epochs": "反復数（1 以上）",
#     "batch_size": "バッチの大きさ（1 以上）",
#     "route_weight": "逸脱していない対局の重み（0 以上）",
#     "canonical_weight": "許される変化の逸脱の重み（0 以上）",
#     "counter_weight": "咎められた逸脱の重み（0 以上）",
#     "weird_weight": "咎められなかった逸脱の重み（0 以上）"
#   },
#   "エラー": {"ValueError": "範囲外の値の時"},
#   "補足": ["既定値は仮の値（#202）。リーグ対局の結果で tune_bucket_weights により調整する"]
# }
@dataclass(frozen=True)
class SpecialistConfig:
    learning_rate: float = 0.001  # 仮の値: #202（実測後に定義）
    epochs: int = 1  # 仮の値: #202（実測後に定義）
    batch_size: int = 256  # 仮の値: #202（実測後に定義）
    route_weight: float = 1.0  # 仮の値: #202（実測後に定義）
    canonical_weight: float = 1.0  # 仮の値: #202（実測後に定義）
    counter_weight: float = 2.0  # 仮の値: #202（実測後に定義）
    weird_weight: float = 0.5  # 仮の値: #202（実測後に定義）

    # {
    #   "責務": {"__post_init__": "学習設定の各項目が範囲内か検査する"},
    #   "処理": ["学習率が 0 より大きい有限値か検査する", "反復数とバッチが 1 以上か検査する", "区分の重みが 0 以上の有限値か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not (math.isfinite(self.learning_rate) and self.learning_rate > 0.0):
            raise ValueError("learning_rate は 0 より大きい有限値が必要です")
        if self.epochs < 1 or self.batch_size < 1:
            raise ValueError("epochs と batch_size は 1 以上が必要です")
        for name in ("route_weight", "canonical_weight", "counter_weight", "weird_weight"):
            value = getattr(self, name)
            if not (math.isfinite(value) and value >= 0.0):
                raise ValueError(f"{name} は 0 以上の有限値が必要です")

    # {
    #   "責務": {"weight_of": "区分の名前から重みを返す"},
    #   "引数": {"bucket": "route / canonical / counter / weird のいずれか"},
    #   "戻り値": {"weight": "その区分の重み"},
    #   "エラー": {"ValueError": "未知の区分の時"}
    # }
    def weight_of(self, bucket: str) -> float:
        table = {
            ROUTE_BUCKET: self.route_weight,
            "canonical": self.canonical_weight,
            "counter": self.counter_weight,
            "weird": self.weird_weight,
        }
        if bucket not in table:
            raise ValueError("未知の区分です")
        return table[bucket]


# 学習データ 1 手分。局面・区分・重みを保持する。
# {
#   "責務": {"TrainingSample": "学習データ 1 手分の局面と区分と重みを保持する"},
#   "フィールド": {"position_id": "局面の識別子", "bucket": "区分", "weight": "重み（0 以上）"}
# }
@dataclass(frozen=True)
class TrainingSample:
    position_id: str
    bucket: str
    weight: float


# 学習の結果。成果物の場所と sha256、学習設定と Dataset の対応を保持する。
# {
#   "責務": {"SpecialistModel": "学習した専門モデルの識別子・成果物・hash を保持する"},
#   "フィールド": {
#     "model_id": "機械用の識別子", "model_version": "版", "dataset_id": "学習に使った Dataset",
#     "config_hash": "学習設定の hash", "sample_count": "学習データの件数", "artifact_path": "成果物の場所",
#     "artifact_sha256": "成果物の sha256"
#   }
# }
@dataclass(frozen=True)
class SpecialistModel:
    model_id: str
    model_version: str
    dataset_id: str
    config_hash: str
    sample_count: int
    artifact_path: str
    artifact_sha256: str


# 対局 1 件分（出所・局面の列・逸脱の区分）。Recipe の採用結果と対局の記録から作る。
# {
#   "責務": {"GameTrace": "1 件の対局の局面と区分を保持する"},
#   "フィールド": {"provenance": "出所", "positions": "局面の識別子の列", "bucket": "逸脱の区分（逸脱していなければ route）"}
# }
@dataclass(frozen=True)
class GameTrace:
    provenance: Provenance
    positions: tuple[str, ...]
    bucket: str


# 対局の列から重み付きの学習データを作る。
# {
#   "責務": {"build_training_samples": "対局の列を区分ごとの重みをつけた学習データにする"},
#   "処理": ["区分が既知か検査する", "対局の各局面に、その対局の区分の重みを付ける", "局面の並びは対局の順を保つ"],
#   "引数": {"games": "対局の列", "config": "学習設定"},
#   "戻り値": {"samples": "学習データの列"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "未知の区分の時、または対局が空の局面列を持つ時"}
# }
def build_training_samples(games: Sequence[GameTrace], config: SpecialistConfig) -> list[TrainingSample]:
    samples: list[TrainingSample] = []
    for game in games:
        if game.bucket not in TRAINING_BUCKETS:
            raise ValueError("未知の区分の対局があります")
        if not game.positions:
            raise ValueError("局面の無い対局があります")
        weight = config.weight_of(game.bucket)
        for position_id in game.positions:
            samples.append(TrainingSample(position_id=position_id, bucket=game.bucket, weight=weight))
    return samples


# 学習器を呼んで SpecialistModel を作る。学習器は caller が注入する（GPU の学習は既存の仕組みを使う）。
# {
#   "責務": {"train_specialist": "学習データと設定を学習器へ渡し、成果物の sha256 を記録して SpecialistModel を返す"},
#   "処理": [
#     "学習データが空なら失敗する",
#     "学習設定の hash と Dataset の ID を求める",
#     "学習器を成果物の場所へ呼ぶ",
#     "成果物が存在し空でないことを確かめ、sha256 を求める",
#     "SpecialistModel にまとめる"
#   ],
#   "引数": {
#     "recipe": "専門 Dataset の Recipe", "samples": "学習データの列", "config": "学習設定",
#     "trainer": "学習器（samples, config, artifact_path を受け取り、成果物を書く関数）",
#     "artifact_path": "成果物の書き出し先"
#   },
#   "戻り値": {"model": "学習した SpecialistModel"},
#   "副作用": ["trainer が artifact_path へ書く"],
#   "エラー": {"ValueError": "学習データが空の時", "RuntimeError": "成果物が無い・空の時"}
# }
def train_specialist(
    recipe: TerritoryRecipe,
    samples: Sequence[TrainingSample],
    config: SpecialistConfig,
    trainer: Callable[[Sequence[TrainingSample], SpecialistConfig, Path], None],
    artifact_path: Path,
) -> SpecialistModel:
    if not samples:
        raise ValueError("学習データが空です")
    settings_hash = config_hash(dataclasses.asdict(config))
    trainer(samples, config, artifact_path)
    if not artifact_path.is_file() or artifact_path.stat().st_size == 0:
        raise RuntimeError("学習器が成果物を書きませんでした")
    digest = hashlib.sha256(artifact_path.read_bytes()).hexdigest()
    return SpecialistModel(
        model_id=f"banken_nunu_specialist_{recipe.dataset_id}",
        model_version="1",
        dataset_id=recipe.dataset_id,
        config_hash=settings_hash,
        sample_count=len(samples),
        artifact_path=str(artifact_path),
        artifact_sha256=digest,
    )


# リーグ対局の結果から区分ごとの重みを 1 段階だけ調整する。数値の自動調整の入口（#202）。
# {
#   "責務": {"tune_bucket_weights": "区分ごとの勝率が 0.5 以上なら重みを増やし、未満なら減らす"},
#   "処理": [
#     "対局数が 0 の区分は変えない",
#     "勝率が 0.5 以上なら step だけ増やし、未満なら step だけ減らす",
#     "結果を bounds の範囲に収める"
#   ],
#   "引数": {
#     "config": "現在の学習設定",
#     "results": "区分から（勝ち数, 対局数）への対応",
#     "step": "1 回の調整幅（0 より大きい）",
#     "bounds": "重みの下限と上限の組"
#   },
#   "戻り値": {"config": "重みを調整した新しい学習設定（入力は変えない）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "勝ち数が不正・未知の区分・step や bounds が不正な時"}
# }
def tune_bucket_weights(
    config: SpecialistConfig,
    results: Mapping[str, tuple[int, int]],
    step: float = BUCKET_WEIGHT_STEP,
    bounds: tuple[float, float] = BUCKET_WEIGHT_BOUNDS,
) -> SpecialistConfig:
    if not (math.isfinite(step) and step > 0.0):
        raise ValueError("step は 0 より大きい有限値が必要です")
    low, high = bounds
    if not (0.0 <= low <= high):
        raise ValueError("bounds は 0 以上で下限が上限以下である必要があります")
    updates: dict[str, float] = {}
    for bucket, (wins, games) in results.items():
        if bucket not in TRAINING_BUCKETS:
            raise ValueError("未知の区分の結果があります")
        if wins < 0 or games < 0 or wins > games:
            raise ValueError("勝ち数と対局数が不正です")
        if games == 0:
            continue
        current = config.weight_of(bucket)
        moved = current + step if wins / games >= 0.5 else current - step
        updates[_FIELD_OF_BUCKET[bucket]] = min(high, max(low, moved))
    return dataclasses.replace(config, **updates)


# 区分の名前から学習設定のフィールド名への対応。
_FIELD_OF_BUCKET = {
    ROUTE_BUCKET: "route_weight",
    "canonical": "canonical_weight",
    "counter": "counter_weight",
    "weird": "weird_weight",
}
