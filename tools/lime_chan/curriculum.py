"""学習バッチの比率を決め、成功率に応じて難易度と比率を自動調整する（Issue #310 の Curriculum）。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Mapping

from manifest import DEFAULT_SETTINGS

# バッチの区分（general replay、最近の失敗、過去の難例、生成した敵対例、無作為の監査）。
MIX_KEYS = tuple(DEFAULT_SETTINGS["curriculum_mix"].keys())

# 1 回の調整で動かす比率の量。仮の値: #310
SHIFT_STEP = 0.05
# 難易度の上限。仮の値: #310
MAX_DIFFICULTY = 10


# {
#   "責務": {"CurriculumError": "カリキュラムの入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CurriculumError": "区分が足りない、比率が負・有限でない、成功率が範囲外のとき送出される"}
# }
class CurriculumError(ValueError):
    pass


# {
#   "責務": {"CurriculumState": "現在の難易度と、区分ごとの比率を保持する"},
#   "フィールド": {"difficulty": "0 以上の難易度", "mix": "区分名から比率（合計 1）への対応"},
#   "補足": ["状態は不変。調整は新しい状態を返す"]
# }
@dataclass(frozen=True)
class CurriculumState:
    difficulty: int
    mix: Mapping[str, float]


# {
#   "責務": {"normalize_mix": "比率の辞書を検査し、合計が 1 になるよう正規化する"},
#   "処理": [
#     "区分名が MIX_KEYS と一致するか検査する",
#     "各比率が 0 以上の有限な数か検査する",
#     "合計で割って正規化する"
#   ],
#   "引数": {"mix": "区分名から比率への辞書"},
#   "戻り値": {"mix": "合計 1 の比率の辞書"},
#   "エラー": {"CurriculumError": "区分名の不一致、負の値、合計が 0 のとき"}
# }
def normalize_mix(mix: Mapping[str, float]) -> dict[str, float]:
    if set(mix) != set(MIX_KEYS):
        raise CurriculumError(f"区分は {MIX_KEYS} と一致させてください")
    for name, value in mix.items():
        if not math.isfinite(value) or value < 0:
            raise CurriculumError(f"比率 {name} は 0 以上の有限な数で指定してください")
    total = sum(mix.values())
    if total <= 0:
        raise CurriculumError("比率の合計は正である必要があります")
    return {name: mix[name] / total for name in MIX_KEYS}


# {
#   "責務": {"adjust_curriculum": "成功率に応じて難易度と比率を 1 段階だけ動かす"},
#   "処理": [
#     "成功率が上限以上なら難易度を上げ、生成した敵対例の比率を増やす（通常の再生の下限は守る）",
#     "成功率が下限以下なら難易度を下げ、通常の再生の比率を増やす",
#     "それ以外は変えない",
#     "比率を正規化する"
#   ],
#   "引数": {
#     "state": "現在の CurriculumState",
#     "success_rate": "直近の克服の成功率 0 から 1",
#     "up_rate": "難易度を上げる成功率（省略時は DEFAULT_SETTINGS）",
#     "down_rate": "難易度を下げる成功率（省略時は DEFAULT_SETTINGS）"
#   },
#   "戻り値": {"state": "調整後の CurriculumState"},
#   "エラー": {"CurriculumError": "成功率が範囲外、または上限と下限が逆のとき"},
#   "補足": ["通常の再生の比率は general_replay_min を下回らない（忘却防止）"]
# }
def adjust_curriculum(
    state: CurriculumState,
    success_rate: float,
    up_rate: float | None = None,
    down_rate: float | None = None,
) -> CurriculumState:
    up = DEFAULT_SETTINGS["difficulty_up_rate"] if up_rate is None else up_rate
    down = DEFAULT_SETTINGS["difficulty_down_rate"] if down_rate is None else down_rate
    if not math.isfinite(success_rate) or not 0 <= success_rate <= 1:
        raise CurriculumError("成功率は 0 から 1 の有限な数で指定してください")
    if down > up:
        raise CurriculumError("難易度を下げる成功率は、上げる成功率以下にしてください")
    mix = normalize_mix(state.mix)
    difficulty = state.difficulty
    floor = DEFAULT_SETTINGS["general_replay_min"]
    if success_rate >= up:
        difficulty = min(MAX_DIFFICULTY, difficulty + 1)
        # 通常の再生の下限を守る範囲で、通常の再生から敵対例へ移す。
        move = min(SHIFT_STEP, max(0.0, mix["general_replay"] - floor))
        mix["general_replay"] -= move
        mix["generated_adversarial"] += move
    elif success_rate <= down:
        difficulty = max(0, difficulty - 1)
        move = min(SHIFT_STEP, mix["generated_adversarial"])
        mix["generated_adversarial"] -= move
        mix["general_replay"] += move
    return CurriculumState(difficulty=difficulty, mix=normalize_mix(mix))


# {
#   "責務": {"split_batch": "バッチの大きさを、区分の比率に従って整数の件数へ割り振る"},
#   "処理": [
#     "各区分の件数を比率から切り捨てて求める",
#     "残りを小数部分の大きい順（同点は区分名順）に 1 件ずつ配る",
#     "件数の合計がバッチの大きさに一致することを保つ"
#   ],
#   "引数": {"batch_size": "バッチの大きさ（1 以上の整数）", "mix": "区分名から比率への辞書"},
#   "戻り値": {"counts": "区分名から件数への辞書（合計は batch_size）"},
#   "エラー": {"CurriculumError": "バッチの大きさが 1 未満、または比率が不正なとき"}
# }
def split_batch(batch_size: int, mix: Mapping[str, float]) -> dict[str, int]:
    if isinstance(batch_size, bool) or not isinstance(batch_size, int) or batch_size < 1:
        raise CurriculumError("batch_size は 1 以上の整数で指定してください")
    normalized = normalize_mix(mix)
    exact = {name: batch_size * normalized[name] for name in MIX_KEYS}
    counts = {name: math.floor(exact[name]) for name in MIX_KEYS}
    remaining = batch_size - sum(counts.values())
    order = sorted(MIX_KEYS, key=lambda name: (-(exact[name] - counts[name]), name))
    for name in order[:remaining]:
        counts[name] += 1
    return counts
