#!/usr/bin/env python3
"""番犬ヌーヌーの NN 専門モデルの接続部品（標準ライブラリのみ、#512 / #202 の分割 5 の続き）。

軽量モデル（specialist.py の FrequencySpecialist）と同じ I/F（fit / select_move / to_dict）で、
NN の推論器と学習器を caller が注入して差し替えられるようにします。
この部品は torch を import せず、GPU の確保や実際の学習も行いません。
実際の NN・学習の実行は、学習データの規模と学習環境を決めた後の別作業です（#512）。
合法手のマスクと、NN が候補を出せない時の fallback の合図（None）を決める純粋ロジックを含みます。
学習データの行列化（x・pi・v）と、局面の特徴量・着手の番号・推論器・学習器の注入口も含みます（#512）。特徴量の実装は注入で受け取ります。
将棋の SFEN から入力ベクトルを作る関数（sfen_to_feature）も標準ライブラリだけで持ちます（#512 / #202）。
"""

from __future__ import annotations

import dataclasses
import hashlib
import json
import math
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

# 学習・推論の実行先。GPU を既定とし、CPU は GPU が無い時の明示的なフォールバックに限る。
DEVICE_CUDA = "cuda"
DEVICE_CPU = "cpu"
KNOWN_DEVICES = (DEVICE_CUDA, DEVICE_CPU)


# NN 専門モデルの学習設定。学習の数値と実行先・同時実行数を保持する。
# {
#   "責務": {"NeuralSpecialistConfig": "NN 専門モデルの学習の数値と実行先・同時実行数を保持する"},
#   "フィールド": {
#     "learning_rate": "学習率（0 より大きい有限値）",
#     "epochs": "反復数（1 以上）",
#     "batch_size": "バッチの大きさ（1 以上）",
#     "device": "実行先（cuda または cpu）",
#     "allow_cpu_fallback": "GPU が無い時に CPU へ落としてよいか",
#     "max_concurrent_jobs": "同時に起動する重い学習・推論の数（1 のみ）"
#   },
#   "エラー": {"ValueError": "範囲外の値・未知の実行先・同時実行数が 1 でない時"},
#   "補足": [
#     "既定値は理由付きの初期値（#512）。learning_core の TrainConfig と同じ値を使い、実測で変える時は #512 の結果で更新する",
#     "クラウドに共有キューは無いため、同時実行数は 1 に固定する"
#   ]
# }
@dataclass(frozen=True)
class NeuralSpecialistConfig:
    # 理由: AdamW の学習率の標準的な初期値。tools/learning_core/trainer.py の TrainConfig と同じ（#512）
    learning_rate: float = 0.001
    # 理由: 1 巡だけの学習を既定にし、GPU 時間を無断で増やさない安全側の上限（#512）
    epochs: int = 1
    # 理由: tools/learning_core/trainer.py の TrainConfig と同じミニバッチの行数（#512）
    batch_size: int = 256
    device: str = DEVICE_CUDA
    allow_cpu_fallback: bool = False
    max_concurrent_jobs: int = 1

    # {
    #   "責務": {"__post_init__": "学習設定の各項目が範囲内か検査する"},
    #   "処理": [
    #     "学習率が 0 より大きい有限値か検査する",
    #     "反復数とバッチが 1 以上か検査する",
    #     "実行先が既知か検査する",
    #     "同時実行数が 1 か検査する"
    #   ],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not (math.isfinite(self.learning_rate) and self.learning_rate > 0.0):
            raise ValueError("learning_rate は 0 より大きい有限値が必要です")
        if self.epochs < 1 or self.batch_size < 1:
            raise ValueError("epochs と batch_size は 1 以上が必要です")
        if self.device not in KNOWN_DEVICES:
            raise ValueError("device は cuda か cpu が必要です")
        if self.max_concurrent_jobs != 1:
            raise ValueError(
                "max_concurrent_jobs は 1 のみ使えます（共有キューが無いため）"
            )

    # {
    #   "責務": {"resolve_device": "GPU の有無と設定から、実際に使う実行先を決める"},
    #   "処理": [
    #     "device が cuda で GPU があれば cuda を返す",
    #     "GPU が無く allow_cpu_fallback が真なら cpu を返す",
    #     "それ以外は失敗する（CPU へ黙って落とさない）"
    #   ],
    #   "引数": {"gpu_available": "GPU が使えるか"},
    #   "戻り値": {"device": "実際に使う実行先（cuda または cpu）"},
    #   "エラー": {"RuntimeError": "GPU が無く CPU フォールバックも許されていない時"}
    # }
    def resolve_device(self, gpu_available: bool) -> str:
        if gpu_available:
            return DEVICE_CUDA
        if self.allow_cpu_fallback:
            return DEVICE_CPU
        raise RuntimeError("GPU が使えず、CPU へのフォールバックも許可されていません")


# 学習データ 1 件。局面・採用された着手・重みを保持する（局面と着手は不透明な文字列）。
# {
#   "責務": {"NnSample": "NN 専門モデルの学習データ 1 件を保持する"},
#   "フィールド": {"position_id": "局面の識別子", "move": "その局面で指された着手", "weight": "重み（0 以上の有限値）"}
# }
@dataclass(frozen=True)
class NnSample:
    position_id: str
    move: str
    weight: float

    # {
    #   "責務": {"__post_init__": "重みが 0 以上の有限値か検査する"},
    #   "エラー": {"ValueError": "重みが負・無限大・NaN の時"}
    # }
    def __post_init__(self) -> None:
        if not (math.isfinite(self.weight) and self.weight >= 0.0):
            raise ValueError("weight は 0 以上の有限値が必要です")


# 合法手の中から NN の候補で 1 手を選ぶ。候補が 1 つも無ければ None を返し、caller が fallback する。
# {
#   "責務": {"select_move": "合法手だけを候補にし、スコアが最大の手を決定的に選ぶ"},
#   "処理": [
#     "合法手が空なら失敗する",
#     "合法手の重複があれば失敗する",
#     "スコアが無い・有限でない合法手は候補から外す",
#     "スコアが最大の手を選び、同点は文字列の順で最も小さい手を選ぶ"
#   ],
#   "引数": {"scores": "着手から NN のスコアへの対応", "legal_moves": "合法手の列"},
#   "戻り値": {"move": "選んだ着手。候補が無ければ None（fallback の合図）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "合法手が空・重複している時"}
# }
def select_move(scores: Mapping[str, float], legal_moves: Sequence[str]) -> str | None:
    if not legal_moves:
        raise ValueError("合法手が空です")
    if len(set(legal_moves)) != len(legal_moves):
        raise ValueError("合法手に重複があります")
    candidates = [
        (float(scores[move]), move)
        for move in legal_moves
        if move in scores and math.isfinite(float(scores[move]))
    ]
    if not candidates:
        return None
    candidates.sort(key=lambda item: (-item[0], item[1]))
    return candidates[0][1]


# NN 専門モデルの学習の記録。成果物の場所と sha256・学習設定の hash を保持する。
# {
#   "責務": {"NeuralSpecialistRecord": "学習した NN 専門モデルの成果物と hash を保持する"},
#   "フィールド": {
#     "model_id": "機械用の識別子", "sample_count": "学習データの件数",
#     "config_hash": "学習設定の hash", "device": "学習に使った実行先",
#     "artifact_path": "成果物の場所", "artifact_sha256": "成果物の sha256"
#   }
# }
@dataclass(frozen=True)
class NeuralSpecialistRecord:
    model_id: str
    sample_count: int
    config_hash: str
    device: str
    artifact_path: str
    artifact_sha256: str


# 学習設定の hash を求める。キーの順に依らないよう JSON の sort_keys で正規化する。
# {
#   "責務": {"_settings_hash": "学習設定を正規化して sha256 の hash にする"},
#   "引数": {"config": "学習設定"},
#   "戻り値": {"hash": "sha256 の 16 進文字列"}
# }
def _settings_hash(config: NeuralSpecialistConfig) -> str:
    payload = json.dumps(dataclasses.asdict(config), sort_keys=True, ensure_ascii=False)
    return hashlib.sha256(payload.encode("utf-8")).hexdigest()


# NN 専門モデル。推論器と学習器を注入し、軽量モデルと同じ I/F（fit / select_move / to_dict）を持つ。
# {
#   "責務": {"NeuralSpecialist": "NN の推論と学習の口を注入して、専門モデルとして着手を選び学習の記録を残す"},
#   "フィールド": {
#     "_predictor": "局面と合法手から着手のスコアを返す推論器（caller が注入する）",
#     "_config": "学習設定",
#     "_record": "学習の記録（fit の後にだけ入る）"
#   },
#   "補足": ["推論器と学習器は caller が注入する。GPU の確保と実際の学習は既存の仕組みを使う（#512）"]
# }
class NeuralSpecialist:
    # {
    #   "責務": {"__init__": "推論器と学習設定を受け取り、学習の記録を空にする"},
    #   "引数": {"predictor": "局面と合法手からスコアの対応を返す関数", "config": "学習設定"},
    #   "副作用": ["なし"]
    # }
    def __init__(
        self,
        predictor: Callable[[str, Sequence[str]], Mapping[str, float]],
        config: NeuralSpecialistConfig,
    ) -> None:
        self._predictor = predictor
        self._config = config
        self._record: NeuralSpecialistRecord | None = None

    # {
    #   "責務": {"fit": "学習データと設定を学習器へ渡し、成果物の sha256 を記録する"},
    #   "処理": [
    #     "学習データが空なら失敗する",
    #     "学習器を成果物の場所へ呼ぶ（学習器が成果物を書く）",
    #     "成果物が存在し空でないことを確かめ、sha256 を求めて記録する"
    #   ],
    #   "引数": {
    #     "samples": "学習データの列",
    #     "trainer": "学習器（samples, config, artifact_path を受け取り、成果物を書く関数）",
    #     "artifact_path": "成果物の書き出し先",
    #     "gpu_available": "GPU が使えるか（実行先の決定に使う）"
    #   },
    #   "戻り値": {"record": "学習の記録"},
    #   "副作用": ["trainer が artifact_path へ書く", "学習の記録を保持する"],
    #   "エラー": {"ValueError": "学習データが空の時", "RuntimeError": "成果物が無い・空の時、または実行先が決まらない時"}
    # }
    def fit(
        self,
        samples: Sequence[NnSample],
        trainer: Callable[
            [Sequence[NnSample], NeuralSpecialistConfig, Path, str], None
        ],
        artifact_path: Path,
        gpu_available: bool,
    ) -> NeuralSpecialistRecord:
        if not samples:
            raise ValueError("学習データが空です")
        device = self._config.resolve_device(gpu_available)
        trainer(samples, self._config, artifact_path, device)
        if not artifact_path.is_file() or artifact_path.stat().st_size == 0:
            raise RuntimeError("学習器が成果物を書きませんでした")
        digest = hashlib.sha256(artifact_path.read_bytes()).hexdigest()
        self._record = NeuralSpecialistRecord(
            model_id="banken_nunu_neural_specialist",
            sample_count=len(samples),
            config_hash=_settings_hash(self._config),
            device=device,
            artifact_path=str(artifact_path),
            artifact_sha256=digest,
        )
        return self._record

    # {
    #   "責務": {"select_move": "推論器のスコアから合法手の中で 1 手を選ぶ"},
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ着手。候補が無ければ None（fallback の合図）"},
    #   "副作用": ["推論器を 1 回呼ぶ"],
    #   "エラー": {"ValueError": "合法手が空・重複している時"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        return select_move(self._predictor(position_id, legal_moves), legal_moves)

    # {
    #   "責務": {"to_dict": "学習の記録を JSON に保存できる辞書にする"},
    #   "戻り値": {"record": "学習の記録の辞書。未学習の時は None"},
    #   "副作用": ["なし"]
    # }
    def to_dict(self) -> dict | None:
        if self._record is None:
            return None
        return dataclasses.asdict(self._record)


# NN の入出力の形。入力の次元と方策の次元を保持する（#512）。
# {
#   "責務": {"NnFeatureSpec": "NN の入力次元と方策次元を保持し、変換の形を決める"},
#   "フィールド": {
#     "input_dim": "入力ベクトルの次元（1 以上。学習形式の x の列数）",
#     "policy_dim": "方策の次元（1 以上。学習形式の pi の列数）"
#   },
#   "補足": ["既定値は置かない。モデルの入出力の形は caller が学習データと合わせて決める（#512、#428）"]
# }
@dataclass(frozen=True)
class NnFeatureSpec:
    input_dim: int
    policy_dim: int

    # {
    #   "責務": {"__post_init__": "次元が 1 以上の整数か検査する"},
    #   "エラー": {"ValueError": "次元が 1 未満、または整数でない時"}
    # }
    def __post_init__(self) -> None:
        for name, value in (
            ("input_dim", self.input_dim),
            ("policy_dim", self.policy_dim),
        ):
            if isinstance(value, bool) or not isinstance(value, int) or value < 1:
                raise ValueError(f"{name} は 1 以上の整数が必要です")


# 学習データを学習形式の行列（x・pi・v）へ変換する。特徴量化と着手の番号化と価値は caller が注入する（#512）。
# {
#   "責務": {"encode_samples": "NnSample の列を x（入力）・pi（方策の one-hot）・v（価値）の行列にする"},
#   "処理": [
#     "学習データが空なら失敗する",
#     "各局面を encode で入力ベクトルにし、次元と有限性を検査する",
#     "各着手を move_index で番号にし、方策の範囲を検査して one-hot の pi にする",
#     "各件の価値を value_of で求め、有限性を検査する",
#     "重みが 1 でない件は失敗する（learning_core の shard に重みの列が無いため。#428 で決める）"
#   ],
#   "引数": {
#     "samples": "学習データの列",
#     "spec": "NN の入出力の形",
#     "encode": "局面の識別子から入力ベクトルを作る関数（SFEN 等の特徴量化は将棋側の adapter が担う）",
#     "move_index": "着手から方策の番号（0 以上 policy_dim 未満）を返す関数",
#     "value_of": "学習データ 1 件から価値の目標を返す関数"
#   },
#   "戻り値": {"arrays": "(x, pi, v) の組。x と pi は行の列、v は値の列（すべて Python の float）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "学習データが空・次元や番号が範囲外・値が有限でない・重みが 1 でない時"}
# }
def encode_samples(
    samples: Sequence[NnSample],
    spec: NnFeatureSpec,
    encode: Callable[[str], Sequence[float]],
    move_index: Callable[[str], int],
    value_of: Callable[[NnSample], float],
) -> tuple[list[list[float]], list[list[float]], list[float]]:
    if not samples:
        raise ValueError("学習データが空です")
    xs: list[list[float]] = []
    pis: list[list[float]] = []
    vs: list[float] = []
    for sample in samples:
        if sample.weight != 1.0:
            raise ValueError(
                "重みが 1 でない学習データは未対応です（#428 で shard の重みを決める）"
            )
        features = [float(value) for value in encode(sample.position_id)]
        if len(features) != spec.input_dim or not all(
            math.isfinite(v) for v in features
        ):
            raise ValueError("入力ベクトルの次元または値が不正です")
        index = move_index(sample.move)
        if (
            isinstance(index, bool)
            or not isinstance(index, int)
            or not (0 <= index < spec.policy_dim)
        ):
            raise ValueError("着手の番号が方策の範囲外です")
        target = [0.0] * spec.policy_dim
        target[index] = 1.0
        value = float(value_of(sample))
        if not math.isfinite(value):
            raise ValueError("価値の目標が有限ではありません")
        xs.append(features)
        pis.append(target)
        vs.append(value)
    return xs, pis, vs


# 局面の入力を NN に通し、合法手だけのスコアを作る推論器を作る（#512）。
# {
#   "責務": {"make_predictor": "NN の順伝播を注入し、局面と合法手から着手のスコアの対応を返す推論器を作る"},
#   "処理": [
#     "局面を encode で入力ベクトルにし、次元を検査する",
#     "forward に 1 件の入力を渡し、出力の次元（policy_dim）を検査する",
#     "合法手の番号を move_index で求め、範囲外なら失敗する",
#     "合法手ごとに番号の出力をスコアとして返す"
#   ],
#   "引数": {
#     "spec": "NN の入出力の形",
#     "encode": "局面の識別子から入力ベクトルを作る関数",
#     "move_index": "着手から方策の番号を返す関数",
#     "forward": "入力の行の列を受け取り、各行の方策のロジットの列を返す関数（torch 等は caller が包む）"
#   },
#   "戻り値": {"predictor": "NeuralSpecialist に渡す推論器 (position_id, legal_moves) -> scores"},
#   "副作用": ["推論器を呼ぶたびに forward を 1 回呼ぶ"],
#   "エラー": {"ValueError": "次元や番号が範囲外の時", "RuntimeError": "forward の出力の次元が policy_dim と違う時"}
# }
def make_predictor(
    spec: NnFeatureSpec,
    encode: Callable[[str], Sequence[float]],
    move_index: Callable[[str], int],
    forward: Callable[[list[list[float]]], Sequence[Sequence[float]]],
) -> Callable[[str, Sequence[str]], dict[str, float]]:
    def predictor(position_id: str, legal_moves: Sequence[str]) -> dict[str, float]:
        features = [float(value) for value in encode(position_id)]
        if len(features) != spec.input_dim:
            raise ValueError("入力ベクトルの次元が input_dim と違います")
        rows = forward([features])
        if len(rows) != 1 or len(rows[0]) != spec.policy_dim:
            raise RuntimeError("forward の出力の次元が policy_dim と違います")
        logits = rows[0]
        scores: dict[str, float] = {}
        for move in legal_moves:
            index = move_index(move)
            if (
                isinstance(index, bool)
                or not isinstance(index, int)
                or not (0 <= index < spec.policy_dim)
            ):
                raise ValueError("着手の番号が方策の範囲外です")
            scores[move] = float(logits[index])
        return scores

    return predictor


# 学習データを学習形式の行列にし、学習器へ渡す学習器を作る。実際の学習と shard の書き出しは注入する（#512）。
# {
#   "責務": {"make_trainer": "学習データを行列にして shard を書き、学習器を呼ぶ学習器を作る"},
#   "処理": [
#     "encode_samples で (x, pi, v) を作る",
#     "artifact_path と同じ場所の shard.npz へ write_shard で書く",
#     "run_training を shard・設定・成果物の場所・実行先で呼ぶ"
#   ],
#   "引数": {
#     "spec": "NN の入出力の形",
#     "encode": "局面の識別子から入力ベクトルを作る関数",
#     "move_index": "着手から方策の番号を返す関数",
#     "value_of": "学習データ 1 件から価値の目標を返す関数",
#     "write_shard": "(path, x, pi, v) を受け取り shard を書く関数（learning_core の write_shard を caller が渡す）",
#     "run_training": "(shard_path, config, artifact_path, device) を受け取り成果物を書く関数"
#   },
#   "戻り値": {"trainer": "NeuralSpecialist.fit に渡す学習器"},
#   "副作用": ["write_shard が shard を書き、run_training が学習と成果物の書き出しを行う"],
#   "エラー": {"ValueError": "encode_samples の検査に違反した時"}
# }
def make_trainer(
    spec: NnFeatureSpec,
    encode: Callable[[str], Sequence[float]],
    move_index: Callable[[str], int],
    value_of: Callable[[NnSample], float],
    write_shard: Callable[
        [Path, list[list[float]], list[list[float]], list[float]], object
    ],
    run_training: Callable[[Path, NeuralSpecialistConfig, Path, str], None],
) -> Callable[[Sequence[NnSample], NeuralSpecialistConfig, Path, str], None]:
    def trainer(
        samples: Sequence[NnSample],
        config: NeuralSpecialistConfig,
        artifact_path: Path,
        device: str,
    ) -> None:
        xs, pis, vs = encode_samples(samples, spec, encode, move_index, value_of)
        shard_path = Path(artifact_path).parent / "shard.npz"
        write_shard(shard_path, xs, pis, vs)
        run_training(shard_path, config, artifact_path, device)

    return trainer


# SFEN の盤上の駒種の並び。先手は大文字、後手は小文字、成駒は + を付けた 14 種（#202・#512）。
# {
#   "責務": {"SFEN_BOARD_KINDS": "盤上の駒種 14 種の並び（先手・後手で共通の順）"},
#   "補足": ["玉を含む 8 種と、成駒 6 種（と・成香・成桂・成銀・馬・龍）"]
# }
SFEN_BOARD_KINDS: tuple[str, ...] = (
    "P", "L", "N", "S", "G", "B", "R", "K",
    "+P", "+L", "+N", "+S", "+B", "+R",
)
# 持ち駒の駒種の並び（成駒は持ち駒にならず、玉も持ち駒にならない）（#512）。
SFEN_HAND_KINDS: tuple[str, ...] = ("P", "L", "N", "S", "G", "B", "R")
# 持ち駒の各駒種の上限（その駒種の総数）。SFEN の枚数の検査に使う（#512）。
SFEN_HAND_MAX: dict[str, int] = {"P": 18, "L": 4, "N": 4, "S": 4, "G": 4, "B": 2, "R": 2}
# 盤のマス数（9×9）。one-hot の列の単位（#512）。
SFEN_SQUARES = 81
# 盤上の one-hot の列数（先手 14 種 + 後手 14 種 = 28 チャンネル × 81 マス）（#512）。
SFEN_BOARD_DIM = 2 * len(SFEN_BOARD_KINDS) * SFEN_SQUARES
# 持ち駒の枚数の列数（先手 7 種 + 後手 7 種 = 14）（#512）。
SFEN_HAND_DIM = 2 * len(SFEN_HAND_KINDS)
# SFEN 特徴量の次元数の定数（盤上の one-hot 2268 + 持ち駒の枚数 14 = 2282）。既定値ではなく、NnFeatureSpec の input_dim に明示して渡す（#512）。
SFEN_FEATURE_DIM = SFEN_BOARD_DIM + SFEN_HAND_DIM


# 盤上の駒（+ を含む 1〜2 文字）からチャンネル番号を返す。先手は 0〜13、後手は 14〜27（#512）。
# {
#   "責務": {"_board_channel": "盤上の駒の文字から one-hot のチャンネル番号を求める"},
#   "処理": [
#     "大文字なら先手、小文字なら後手の領域を選ぶ",
#     "成駒の + を除いた駒種を 14 種の並びから探す",
#     "既知の駒種でなければ失敗する"
#   ],
#   "引数": {"piece": "SFEN の盤上の駒（例: P、+p、+R）"},
#   "戻り値": {"channel": "0 以上 28 未満のチャンネル番号"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "既知の駒種でない時"}
# }
def _board_channel(piece: str) -> int:
    key = piece.upper()
    if key not in SFEN_BOARD_KINDS:
        raise ValueError(f"盤上の駒の文字が不正です: {piece}")
    color_offset = 0 if piece.lstrip("+").isupper() else len(SFEN_BOARD_KINDS)
    return color_offset + SFEN_BOARD_KINDS.index(key)


# SFEN の局面を入力ベクトル（盤上の one-hot と持ち駒の枚数の連結）にする（#512 / #202）。
# {
#   "責務": {"sfen_to_feature": "SFEN の盤面と持ち駒を、次元 SFEN_FEATURE_DIM の入力ベクトルにする"},
#   "処理": [
#     "SFEN を 4 つの欄に分け、盤面の段が 9 つあることを検査する",
#     "各段を左（9 筋）から右（1 筋）へ読み、駒のマスの one-hot を 1.0 にする（マス番号は 段 × 9 + 筋の並び）",
#     "持ち駒を読み、先手は大文字・後手は小文字の駒種ごとに枚数を書く（枚数は上限以下を検査する）",
#     "盤上の one-hot（先頭 2268 列）の後に持ち駒の枚数（14 列）を連結する"
#   ],
#   "引数": {"sfen": "SFEN の文字列（盤面・手番・持ち駒・手数の 4 欄）"},
#   "戻り値": {"feature": "長さ SFEN_FEATURE_DIM の float の列"},
#   "副作用": ["なし"],
#   "補足": ["手番と手数は入力に含めない（方策の着手は局面の入力とは別に扱う）"],
#   "エラー": {"ValueError": "欄の数・段の数・マス数・駒の文字・持ち駒の書式や上限が不正な時"}
# }
def sfen_to_feature(sfen: str) -> list[float]:
    fields = sfen.split()
    if len(fields) != 4:
        raise ValueError("SFEN は 4 つの欄（盤面・手番・持ち駒・手数）が必要です")
    board_field, _turn, hand_field, _ply = fields
    rows = board_field.split("/")
    if len(rows) != 9:
        raise ValueError("SFEN の盤面は 9 段が必要です")
    features = [0.0] * SFEN_FEATURE_DIM
    for row_index, row in enumerate(rows):
        file_slot = 0
        position = 0
        while position < len(row):
            char = row[position]
            if char in "123456789":
                file_slot += int(char)
                position += 1
                continue
            if char == "+":
                piece = row[position:position + 2]
                position += 2
            else:
                piece = char
                position += 1
            if file_slot >= 9:
                raise ValueError("SFEN の段のマス数が 9 を超えています")
            square = row_index * 9 + file_slot
            features[_board_channel(piece) * SFEN_SQUARES + square] = 1.0
            file_slot += 1
        if file_slot != 9:
            raise ValueError("SFEN の段のマス数が 9 ではありません")
    if hand_field != "-":
        seen: set[tuple[int, str]] = set()
        count_text = ""
        for char in hand_field:
            if char.isdigit():
                count_text += char
                continue
            key = char.upper()
            if key not in SFEN_HAND_KINDS:
                raise ValueError(f"持ち駒の駒種が不正です: {char}")
            color = 0 if char.isupper() else 1
            if (color, key) in seen:
                raise ValueError("持ち駒に同じ駒種が重複しています")
            seen.add((color, key))
            count = int(count_text) if count_text else 1
            count_text = ""
            if not (1 <= count <= SFEN_HAND_MAX[key]):
                raise ValueError("持ち駒の枚数が上限の範囲外です")
            kind_index = SFEN_HAND_KINDS.index(key)
            features[SFEN_BOARD_DIM + color * len(SFEN_HAND_KINDS) + kind_index] = float(count)
        if count_text:
            raise ValueError("持ち駒の枚数の後に駒種がありません")
    return features
