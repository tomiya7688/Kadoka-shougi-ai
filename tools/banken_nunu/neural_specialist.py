#!/usr/bin/env python3
"""番犬ヌーヌーの NN 専門モデルの接続部品（標準ライブラリのみ、#512 / #202 の分割 5 の続き）。

torch は import しません。runner 経由の学習は learning_core.budget の資源設定（1 コア指定）だけを使います。

軽量モデル（v1 の出現回数モデル。参照先の specialist.py は main に無く未確認のため仕様不足、#512）と同じ I/F（fit / select_move / to_dict）で、
NN の推論器と学習器を caller が注入して差し替えられるようにします。
この部品は torch を import せず、GPU の確保や実際の学習も行いません。
実際の NN・学習の実行は、学習データの規模と学習環境を決めた後の別作業です（#512）。
合法手のマスクと、NN が候補を出せない時の fallback の合図（None）を決める純粋ロジックを含みます。
"""

from __future__ import annotations

import dataclasses
import hashlib
import json
import math
import os
import subprocess
import sys
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

# 共通学習基盤の資源の上限（1 コア指定の環境変数の作成に使う）。
_TOOLS_DIR = Path(__file__).resolve().parents[1]
if str(_TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(_TOOLS_DIR))
from learning_core.budget import ResourceBudget, apply_budget  # noqa: E402

# runner に渡すスレッド数（1 コア指定）と、メモリ上限の仮の値（#512）。
RUNNER_THREADS = 1
RUNNER_MEMORY_MB = 2048  # 仮の値: #512（#428 の実測後に定義）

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
#     "既定値は仮の値（#512）。学習データの規模が決まった後に実測して定義する",
#     "クラウドに共有キューは無いため、同時実行数は 1 に固定する"
#   ]
# }
@dataclass(frozen=True)
class NeuralSpecialistConfig:
    learning_rate: float = 0.001  # 仮の値: #512（実測後に定義）
    epochs: int = 1  # 仮の値: #512（実測後に定義）
    batch_size: int = 256  # 仮の値: #512（実測後に定義）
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


# 1 コア指定の runner に渡す環境変数を作り、学習の作業ディレクトリを用意する。
# {
#   "責務": {"runner_environ": "1 コア指定の環境変数を作り、学習の作業ディレクトリを用意する"},
#   "処理": [
#     "元の環境変数の複製を作る",
#     "共通学習基盤の apply_budget で BLAS・OpenMP 系のスレッド数を RUNNER_THREADS に揃える",
#     "作業ディレクトリを作る（apply_budget が行う）"
#   ],
#   "引数": {"work_dir": "学習の作業ディレクトリ", "base_environ": "元にする環境変数の辞書。None なら os.environ"},
#   "戻り値": {"environ": "runner へ渡す環境変数の辞書"},
#   "副作用": ["作業ディレクトリを作る"],
#   "補足": ["RLIMIT_AS は掛けない（GPU の利用時に影響するため）。メモリ上限は環境変数で渡すだけ"]
# }
def runner_environ(
    work_dir: Path, base_environ: Mapping[str, str] | None = None
) -> dict:
    environ = dict(os.environ if base_environ is None else base_environ)
    budget = ResourceBudget(
        threads=RUNNER_THREADS,
        memory_limit_mb=RUNNER_MEMORY_MB,
        work_dir=work_dir,
    )
    apply_budget(budget, environ=environ, enforce_memory=False)
    return environ


# 学習を外部の runner コマンドに任せる学習器を作る（1 コア指定・同期実行・同時実行 1）。
# {
#   "責務": {"make_runner_trainer": "学習データと設定を作業ディレクトリに書き、runner を 1 件ずつ同期実行する学習器を作る"},
#   "処理": [
#     "command が空なら失敗する",
#     "学習データを samples.jsonl（1 行 1 件）に書く",
#     "学習設定を config.json に書く",
#     "command に --samples --config --artifact --device を付けて、1 コア指定の環境変数で実行して待つ",
#     "終了コードが 0 以外なら失敗する"
#   ],
#   "引数": {"command": "runner の起動コマンド（先頭は実行ファイル）", "work_dir": "作業ディレクトリ"},
#   "戻り値": {"trainer": "NeuralSpecialist.fit に渡す学習器"},
#   "副作用": ["作業ディレクトリに入力ファイルを書く", "外部プロセスを 1 つ起動して終わるまで待つ"],
#   "エラー": {"ValueError": "command が空の時", "RuntimeError": "runner が 0 以外で終了した時", "OSError": "作業ディレクトリに書けない時"},
#   "補足": [
#     "接続の仮定（#512）: runner は上の 4 つの引数を受け取り、--artifact に成果物を書いて終了コード 0 で終わる",
#     "runner の本体（GPU 学習）は main に無いため、この関数は受け口にとどめる（実行は caller が行う）"
#   ]
# }
def make_runner_trainer(
    command: Sequence[str], work_dir: Path
) -> Callable[[Sequence[NnSample], NeuralSpecialistConfig, Path, str], None]:
    if not command:
        raise ValueError("runner のコマンドが空です")

    # {
    #   "責務": {"trainer": "学習データ・設定・成果物の場所・実行先を runner へ渡して実行する"},
    #   "引数": {"samples": "学習データの列", "config": "学習設定", "artifact_path": "成果物の書き出し先", "device": "実行先"},
    #   "副作用": ["作業ディレクトリに入力を書く", "runner を起動して待つ"],
    #   "エラー": {"RuntimeError": "runner が 0 以外で終了した時"}
    # }
    def trainer(
        samples: Sequence[NnSample],
        config: NeuralSpecialistConfig,
        artifact_path: Path,
        device: str,
    ) -> None:
        work_dir.mkdir(parents=True, exist_ok=True)
        samples_path = work_dir / "samples.jsonl"
        config_path = work_dir / "config.json"
        with samples_path.open("w", encoding="utf-8") as handle:
            for sample in samples:
                row = {
                    "position_id": sample.position_id,
                    "move": sample.move,
                    "weight": sample.weight,
                }
                handle.write(json.dumps(row, ensure_ascii=False) + "\n")
        config_text = json.dumps(
            dataclasses.asdict(config), ensure_ascii=False, sort_keys=True
        )
        config_path.write_text(config_text, encoding="utf-8")
        argv = [
            *command,
            "--samples",
            str(samples_path),
            "--config",
            str(config_path),
            "--artifact",
            str(artifact_path),
            "--device",
            device,
        ]
        completed = subprocess.run(
            argv, env=runner_environ(work_dir), cwd=work_dir, check=False
        )
        if completed.returncode != 0:
            raise RuntimeError(
                f"runner が終了コード {completed.returncode} で終わりました"
            )

    return trainer


# 学習前後の評価に使う局面 1 件。局面・合法手・正解の着手を保持する。
# {
#   "責務": {"EvalCase": "学習前後の比較に使う評価局面 1 件を保持する"},
#   "フィールド": {
#     "position_id": "局面の識別子",
#     "legal_moves": "合法手の列（1 手以上）",
#     "expected": "正解の着手（合法手に含まれる）"
#   },
#   "エラー": {"ValueError": "合法手が空、または正解が合法手に無い時"}
# }
@dataclass(frozen=True)
class EvalCase:
    position_id: str
    legal_moves: tuple[str, ...]
    expected: str

    # {
    #   "責務": {"__post_init__": "合法手が空でなく、正解を含むか検査する"},
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not self.legal_moves:
            raise ValueError("合法手が空です")
        if self.expected not in self.legal_moves:
            raise ValueError("正解の着手が合法手に含まれていません")


# 学習前後の一致率の比較結果。件数・前後の一致率・差（後 - 前）を保持する。
# {
#   "責務": {"BeforeAfterReport": "学習前後の一致率と差を保持する"},
#   "フィールド": {
#     "case_count": "評価局面の件数",
#     "before_accuracy": "学習前の一致率（0 から 1）",
#     "after_accuracy": "学習後の一致率（0 から 1）",
#     "delta": "学習後から学習前を引いた差"
#   }
# }
@dataclass(frozen=True)
class BeforeAfterReport:
    case_count: int
    before_accuracy: float
    after_accuracy: float
    delta: float


# 着手の選択器が正解と一致した割合を求める。選ばなかった（None）場合は不一致とする。
# {
#   "責務": {"evaluate_accuracy": "選択器の一致率を求める"},
#   "処理": ["各評価局面で選択器を呼び、正解と一致した件数を数える", "件数で割る"],
#   "引数": {"chooser": "局面と合法手から着手を返す関数（None は不一致）", "cases": "評価局面の列（1 件以上）"},
#   "戻り値": {"accuracy": "一致率（0 から 1）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "評価局面が空の時"}
# }
def evaluate_accuracy(
    chooser: Callable[[str, Sequence[str]], str | None],
    cases: Sequence[EvalCase],
) -> float:
    if not cases:
        raise ValueError("評価局面が空です")
    hits = sum(
        1
        for case in cases
        if chooser(case.position_id, case.legal_moves) == case.expected
    )
    return hits / len(cases)


# 学習前後の選択器を同じ評価局面で比べ、一致率の差を求める。
# {
#   "責務": {"compare_before_after": "学習前と学習後の選択器の一致率を同じ局面で比べる"},
#   "処理": ["学習前と学習後の一致率を evaluate_accuracy で求める", "差（後 - 前）を求める"],
#   "引数": {"before": "学習前の選択器", "after": "学習後の選択器（NeuralSpecialist.select_move など）", "cases": "評価局面の列"},
#   "戻り値": {"report": "比較結果"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "評価局面が空の時"}
# }
def compare_before_after(
    before: Callable[[str, Sequence[str]], str | None],
    after: Callable[[str, Sequence[str]], str | None],
    cases: Sequence[EvalCase],
) -> BeforeAfterReport:
    before_accuracy = evaluate_accuracy(before, cases)
    after_accuracy = evaluate_accuracy(after, cases)
    return BeforeAfterReport(
        case_count=len(cases),
        before_accuracy=before_accuracy,
        after_accuracy=after_accuracy,
        delta=after_accuracy - before_accuracy,
    )
