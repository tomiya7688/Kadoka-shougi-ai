"""Policy Distillation の教師分布を統合し、soft target・教師の重み・損失・不一致の記録を作る（numpy のみ）。"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Dict, List, Sequence, Tuple

import numpy as np

# 教師の種類。Full（完全探索）・Integrated（統合 AI）・External（外部 AI）の3つだけを使える。
TEACHER_KINDS = ("full", "integrated", "external")
# 温度の既定値。1.0 は教師の分布をそのまま使う（温度を掛けない）。根拠: 実データでの調整は未実施（依存: Issue #428 の調整）。
DEFAULT_TEMPERATURE = 1.0
# 分布の和が 1 からずれてよい許容差。
PROB_TOLERANCE = 1e-6


# {
#   "責務": {"TeacherPolicy": "1つの教師が1つの局面で出した着手の確率分布と、その教師の強さ・確信度を保持する"},
#   "フィールド": {
#     "teacher_id": "教師の識別子（同じ統合で一意）",
#     "kind": "教師の種類（full・integrated・external のいずれか）",
#     "distribution": "着手（USI 文字列）から確率への辞書。確率の和は 1",
#     "strength": "教師の強さ（0 以上の有限値）。重みの元にする",
#     "confidence": "教師の確信度（0 以上 1 以下）。重みの元にする"
#   },
#   "処理": ["識別子・種類を検査する", "確率が 0 以上の有限値で、和が 1 か検査する", "強さと確信度の範囲を検査する"],
#   "エラー": {"ValueError": "識別子が空、種類が不正、確率が不正、強さ・確信度が範囲外のとき"},
#   "補足": ["入力の分布は教師の出力をそのまま渡す。正規化はしない（和が 1 でない場合は作り直しを求める）"]
# }
@dataclass(frozen=True)
class TeacherPolicy:
    teacher_id: str
    kind: str
    distribution: Dict[str, float]
    strength: float
    confidence: float

    # {
    #   "責務": {"__post_init__": "教師の入力が仕様を満たすか検査する"},
    #   "処理": ["識別子と種類を検査する", "各着手の確率が有限かつ 0 以上か検査する", "確率の和が 1 か検査する", "強さと確信度の範囲を検査する"],
    #   "引数": {},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "いずれかの検査に失敗したとき"}
    # }
    def __post_init__(self) -> None:
        if not self.teacher_id:
            raise ValueError("teacher_id が空です")
        if self.kind not in TEACHER_KINDS:
            raise ValueError(f"教師の種類が不正です: {self.kind!r}（使えるのは {TEACHER_KINDS}）")
        if not self.distribution:
            raise ValueError(f"教師 {self.teacher_id} の着手分布が空です")
        for move, prob in self.distribution.items():
            if not isinstance(move, str) or not move:
                raise ValueError(f"教師 {self.teacher_id} の着手の表記が不正です")
            if not math.isfinite(prob) or prob < 0:
                raise ValueError(f"教師 {self.teacher_id} の確率が不正です: {move}={prob}")
        total = sum(self.distribution.values())
        if abs(total - 1.0) > PROB_TOLERANCE:
            raise ValueError(f"教師 {self.teacher_id} の確率の和が 1 ではありません: {total}")
        if not math.isfinite(self.strength) or self.strength < 0:
            raise ValueError(f"教師 {self.teacher_id} の強さは 0 以上の有限値で指定してください")
        if not math.isfinite(self.confidence) or not 0.0 <= self.confidence <= 1.0:
            raise ValueError(f"教師 {self.teacher_id} の確信度は 0 以上 1 以下で指定してください")


# {
#   "責務": {"check_teachers": "教師の列が空でなく、識別子が重複しないか検査する"},
#   "処理": ["空でないか検査する", "識別子の重複が無いか検査する"],
#   "引数": {"teachers": "TeacherPolicy の列"},
#   "戻り値": [],
#   "エラー": {"ValueError": "教師が無い、または識別子が重複するとき"}
# }
def check_teachers(teachers: Sequence[TeacherPolicy]) -> None:
    if not teachers:
        raise ValueError("教師が1つもありません")
    ids = [t.teacher_id for t in teachers]
    if len(set(ids)) != len(ids):
        raise ValueError(f"教師の識別子が重複しています: {ids}")


# {
#   "責務": {"build_action_space": "全教師の着手の和集合を、決まった順序（昇順）の着手一覧にする"},
#   "処理": ["全教師の着手を集める", "昇順に並べる"],
#   "引数": {"teachers": "TeacherPolicy の列"},
#   "戻り値": {"actions": "着手（USI 文字列）の昇順リスト"}
# }
def build_action_space(teachers: Sequence[TeacherPolicy]) -> List[str]:
    moves = set()
    for teacher in teachers:
        moves.update(teacher.distribution.keys())
    return sorted(moves)


# {
#   "責務": {"to_vector": "着手ごとの確率を、着手一覧の順に並んだベクトルにする"},
#   "処理": ["着手一覧の各着手の確率を取り出す", "分布に無い着手は 0 とする"],
#   "引数": {"distribution": "着手から確率への辞書", "actions": "着手一覧"},
#   "戻り値": {"vector": "float64 の1次元配列"}
# }
def to_vector(distribution: Dict[str, float], actions: Sequence[str]) -> np.ndarray:
    return np.array([distribution.get(move, 0.0) for move in actions], dtype=np.float64)


# {
#   "責務": {"temper": "確率分布に温度を掛け、正規化して返す（温度が大きいほど平らになる）"},
#   "処理": ["温度が 0 より大きい有限値か検査する", "各確率を 1/温度 乗する", "和で割って正規化する"],
#   "引数": {"probs": "確率のベクトル", "temperature": "温度（0 より大きい）"},
#   "戻り値": {"tempered": "温度を掛けた後の確率ベクトル"},
#   "エラー": {"ValueError": "温度が 0 以下、または有限でないとき"}
# }
def temper(probs: np.ndarray, temperature: float) -> np.ndarray:
    if not math.isfinite(temperature) or temperature <= 0:
        raise ValueError(f"温度は 0 より大きい有限値で指定してください: {temperature}")
    if temperature == 1.0:
        return probs.copy()
    powered = np.power(probs, 1.0 / temperature)
    return powered / powered.sum()


# {
#   "責務": {"teacher_weights": "教師ごとの重みを、強さ×確信度の比で作る（和は 1）"},
#   "処理": ["各教師の強さ×確信度を求める", "合計が 0 なら重みを作れないと判定する", "合計で割って正規化する"],
#   "引数": {"teachers": "TeacherPolicy の列"},
#   "戻り値": {"weights": "教師の順に並んだ重みの配列（和は 1）"},
#   "エラー": {"ValueError": "全教師の強さ×確信度の合計が 0 のとき（均等な重みへは逃げない）"},
#   "補足": ["強さ（例: リーグの Rating からの換算）は呼び出し側が決める。換算の方式は未実装（依存: League Rating の接続）"]
# }
def teacher_weights(teachers: Sequence[TeacherPolicy]) -> np.ndarray:
    raw = np.array([t.strength * t.confidence for t in teachers], dtype=np.float64)
    total = raw.sum()
    if total <= 0:
        raise ValueError("教師の強さ×確信度の合計が 0 のため、重みを作れません")
    return raw / total


# {
#   "責務": {"_entropy": "確率ベクトルのエントロピー（自然対数）を返す"},
#   "処理": ["0 より大きい要素の -p ln p を足す"],
#   "引数": {"probs": "確率のベクトル"},
#   "戻り値": {"entropy": "エントロピー（0 以上）"}
# }
def _entropy(probs: np.ndarray) -> float:
    nonzero = probs[probs > 0]
    return float(-np.sum(nonzero * np.log(nonzero)))


# {
#   "責務": {"jensen_shannon": "2つの分布の Jensen-Shannon ダイバージェンス（自然対数、0 以上 ln2 以下）を返す"},
#   "処理": ["平均分布を作る", "平均分布のエントロピーから2つの分布のエントロピー平均を引く"],
#   "引数": {"p": "分布1", "q": "分布2"},
#   "戻り値": {"divergence": "Jensen-Shannon ダイバージェンス"}
# }
def jensen_shannon(p: np.ndarray, q: np.ndarray) -> float:
    mixture = (p + q) / 2.0
    return max(0.0, _entropy(mixture) - (_entropy(p) + _entropy(q)) / 2.0)


# {
#   "責務": {"disagreement": "教師どうしの不一致（分布の差と最善手の食い違い）を数える"},
#   "処理": ["全ペアの Jensen-Shannon ダイバージェンスを求める", "平均と最大を取る", "各教師の最善手（最大確率の着手）の種類数を数える"],
#   "引数": {"vectors": "教師ごとの確率ベクトル（行が教師、列が着手一覧）", "actions": "着手一覧"},
#   "戻り値": {"summary": "pair_count・mean_js・max_js・distinct_top_moves を持つ辞書"},
#   "補足": ["教師が1つだけなら不一致は 0、最善手の種類は 1 とする", "最善手の同率は着手一覧で先の着手を採る"]
# }
def disagreement(vectors: np.ndarray, actions: Sequence[str]) -> dict:
    count = vectors.shape[0]
    tops = {actions[int(np.argmax(row))] for row in vectors}
    divergences = [
        jensen_shannon(vectors[i], vectors[j]) for i in range(count) for j in range(i + 1, count)
    ]
    return {
        "pair_count": len(divergences),
        "mean_js": float(np.mean(divergences)) if divergences else 0.0,
        "max_js": float(np.max(divergences)) if divergences else 0.0,
        "distinct_top_moves": len(tops),
    }


# {
#   "責務": {"soft_target": "教師の分布を重みで混ぜ、1つの soft target（和 1）を作る"},
#   "処理": ["教師の確率を着手一覧のベクトルにする", "温度を各教師の分布に掛ける", "教師の重みで加重平均を取る"],
#   "引数": {"teachers": "TeacherPolicy の列", "temperature": "温度（0 より大きい）"},
#   "戻り値": {"actions": "着手一覧", "target": "soft target の配列（着手一覧の順）", "weights": "教師の重み"},
#   "エラー": {"ValueError": "教師が不正、重みを作れない、または温度が不正なとき"}
# }
def soft_target(
    teachers: Sequence[TeacherPolicy], temperature: float = DEFAULT_TEMPERATURE
) -> Tuple[List[str], np.ndarray, np.ndarray]:
    check_teachers(teachers)
    actions = build_action_space(teachers)
    weights = teacher_weights(teachers)
    target = np.zeros(len(actions), dtype=np.float64)
    for weight, teacher in zip(weights, teachers):
        target += weight * temper(to_vector(teacher.distribution, actions), temperature)
    return actions, target, weights


# {
#   "責務": {"build_distill_record": "教師の分布・重み・不一致・soft target を1つの記録（JSON 用の辞書）にする"},
#   "処理": ["soft target と重みを作る", "各教師の元の分布を保存する（不一致を捨てない）", "不一致の要約を求める", "数値を JSON 用の値にする"],
#   "引数": {"teachers": "TeacherPolicy の列", "temperature": "温度（0 より大きい）"},
#   "戻り値": {"record": "temperature・actions・target・teachers・disagreement を持つ辞書"},
#   "エラー": {"ValueError": "soft_target と同じ条件で失敗したとき"}
# }
def build_distill_record(
    teachers: Sequence[TeacherPolicy], temperature: float = DEFAULT_TEMPERATURE
) -> dict:
    actions, target, weights = soft_target(teachers, temperature)
    raw_vectors = np.stack([to_vector(t.distribution, actions) for t in teachers])
    return {
        "temperature": float(temperature),
        "actions": list(actions),
        "target": [float(x) for x in target],
        "teachers": [
            {
                "teacher_id": t.teacher_id,
                "kind": t.kind,
                "strength": float(t.strength),
                "confidence": float(t.confidence),
                "weight": float(weights[i]),
                "distribution": {move: float(p) for move, p in t.distribution.items()},
            }
            for i, t in enumerate(teachers)
        ],
        "disagreement": disagreement(raw_vectors, actions),
    }


# {
#   "責務": {"soft_cross_entropy": "生徒の logits と soft target の交差エントロピーを返す（学習の損失）"},
#   "処理": ["logits を最大値で引いて数値を安定させる", "log softmax を求める", "target と内積を取り、符号を反転する"],
#   "引数": {"logits": "生徒の出力（着手一覧の順）", "target": "soft target（和 1）"},
#   "戻り値": {"loss": "損失（自然対数）"},
#   "エラー": {"ValueError": "形状が違う、または target の和が 1 でないとき"}
# }
def soft_cross_entropy(logits: np.ndarray, target: np.ndarray) -> float:
    _check_pair(logits, target)
    shifted = logits - logits.max()
    log_probs = shifted - np.log(np.exp(shifted).sum())
    return float(-np.sum(target * log_probs))


# {
#   "責務": {"soft_cross_entropy_grad": "損失の logits に対する勾配（softmax(logits) - target）を返す"},
#   "処理": ["logits の softmax を求める", "target を引く"],
#   "引数": {"logits": "生徒の出力", "target": "soft target（和 1）"},
#   "戻り値": {"grad": "logits と同じ形の勾配"},
#   "エラー": {"ValueError": "形状が違う、または target の和が 1 でないとき"}
# }
def soft_cross_entropy_grad(logits: np.ndarray, target: np.ndarray) -> np.ndarray:
    _check_pair(logits, target)
    shifted = np.exp(logits - logits.max())
    return shifted / shifted.sum() - target


# {
#   "責務": {"_check_pair": "logits と target の形状と target の和を検査する"},
#   "処理": ["形状が一致するか検査する", "target の和が 1 か検査する"],
#   "引数": {"logits": "生徒の出力", "target": "soft target"},
#   "戻り値": [],
#   "エラー": {"ValueError": "形状が違う、または和が 1 でないとき"}
# }
def _check_pair(logits: np.ndarray, target: np.ndarray) -> None:
    if logits.shape != target.shape:
        raise ValueError(f"logits と target の形状が違います: {logits.shape} と {target.shape}")
    if abs(float(target.sum()) - 1.0) > PROB_TOLERANCE:
        raise ValueError(f"target の和が 1 ではありません: {float(target.sum())}")
