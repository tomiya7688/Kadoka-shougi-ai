"""トレーニングセンターの成果物の共有 I/F と、賢者メリースライムの Expert 連携 I/F を定める（Issue #310）。"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass
from typing import Any, Callable, Mapping, Sequence

from curriculum import MAX_DIFFICULTY
from schema import FailureRecord, from_dict

# 成果物の種類（Issue #310 の「生成artifact」）。
ARTIFACT_KINDS = (
    "hard_position_pack",
    "failure_cluster",
    "regression_test",
    "adversarial_opponent",
    "relabeled_candidate",
    "difficulty_metadata",
    "root_cause_metadata",
)


# {
#   "責務": {"ExchangeError": "成果物や Expert 連携の入力に不備があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"ExchangeError": "種類が未知、値が不正、JSON 行が壊れているときに送出される"}
# }
class ExchangeError(ValueError):
    pass


# {
#   "責務": {"TrainingCenterArtifact": "トレーニングセンターの成果物 1 件（種類、由来、難易度、中身）を保持する"},
#   "フィールド": {
#     "artifact_id": "成果物の ID",
#     "kind": "ARTIFACT_KINDS のいずれか",
#     "source_ai": "作った AI の ID（ライムちゃんは lime_chan、賢者メリースライムは sage_merry_slime）",
#     "source_version": "作った版の番号（1 以上）",
#     "difficulty": "難易度（0 以上の整数）",
#     "root_cause_tags": "根本原因の分類の一覧",
#     "payload": "成果物の中身（JSON にできる値）",
#     "provenance": "由来の記録（JSON にできる値）"
#   },
#   "補足": ["他の AI は成果物を強制的に学ばない。適用の可否と重みは消費側の ConsumerProfile が決める"]
# }
@dataclass(frozen=True)
class TrainingCenterArtifact:
    artifact_id: str
    kind: str
    source_ai: str
    source_version: int
    difficulty: int
    root_cause_tags: tuple[str, ...]
    payload: Mapping[str, Any]
    provenance: Mapping[str, Any]


# {
#   "責務": {"ConsumerProfile": "消費側 AI が、成果物の種類ごとの重みと難易度の範囲を定める"},
#   "フィールド": {
#     "ai_id": "消費側 AI の ID",
#     "weights": "種類から重み（0 から 1）への辞書。書かれていない種類は使わない",
#     "min_difficulty": "使う難易度の下限",
#     "max_difficulty": "使う難易度の上限",
#     "accepted_tags": "使う根本原因の分類の集合（空なら分類で絞らない）"
#   }
# }
@dataclass(frozen=True)
class ConsumerProfile:
    ai_id: str
    weights: Mapping[str, float]
    min_difficulty: int = 0
    max_difficulty: int = MAX_DIFFICULTY
    accepted_tags: frozenset[str] = frozenset()


# {
#   "責務": {"validate_artifact": "成果物の項目が共有 I/F の規則を満たすか検査する"},
#   "処理": [
#     "ID と AI の ID が空でないか検査する",
#     "種類が ARTIFACT_KINDS にあるか検査する",
#     "版と難易度が範囲内の整数か検査する",
#     "payload と provenance が JSON にできるか検査する"
#   ],
#   "引数": {"artifact": "検査する TrainingCenterArtifact"},
#   "戻り値": {"artifact": "検査を通った同じ成果物"},
#   "エラー": {"ExchangeError": "どれかの項目が不正なとき"}
# }
def validate_artifact(artifact: TrainingCenterArtifact) -> TrainingCenterArtifact:
    for name in ("artifact_id", "source_ai"):
        if not getattr(artifact, name).strip():
            raise ExchangeError(f"{name} は空にできません")
    if artifact.kind not in ARTIFACT_KINDS:
        raise ExchangeError(f"未知の成果物の種類です: {artifact.kind}")
    if isinstance(artifact.source_version, bool) or not isinstance(artifact.source_version, int) or artifact.source_version < 1:
        raise ExchangeError("source_version は 1 以上の整数で指定してください")
    if isinstance(artifact.difficulty, bool) or not isinstance(artifact.difficulty, int) or artifact.difficulty < 0:
        raise ExchangeError("difficulty は 0 以上の整数で指定してください")
    try:
        json.dumps({"p": artifact.payload, "v": artifact.provenance}, ensure_ascii=False, sort_keys=True)
    except (TypeError, ValueError) as error:
        raise ExchangeError("payload と provenance は JSON にできる値で指定してください") from error
    return artifact


# {
#   "責務": {"select_artifacts": "消費側 AI の設定に従い、使う成果物と重みを選ぶ"},
#   "処理": [
#     "重みが 0 より大きい種類だけを残す",
#     "難易度が範囲内か、分類が指定に合うかを検査する",
#     "成果物の ID 順に並べる"
#   ],
#   "引数": {"artifacts": "TrainingCenterArtifact の一覧", "profile": "消費側の ConsumerProfile"},
#   "戻り値": {"selected": "(成果物, 重み) の組の一覧"},
#   "エラー": {"ExchangeError": "重みが 0 から 1 の有限な数でないとき"},
#   "補足": ["選ばれなかった成果物は、消費側では学習に使わない（強制しない）"]
# }
def select_artifacts(
    artifacts: Sequence[TrainingCenterArtifact],
    profile: ConsumerProfile,
) -> list[tuple[TrainingCenterArtifact, float]]:
    for kind, weight in profile.weights.items():
        if not math.isfinite(weight) or not 0 <= weight <= 1:
            raise ExchangeError(f"重み {kind} は 0 から 1 の有限な数で指定してください")
    selected: list[tuple[TrainingCenterArtifact, float]] = []
    for artifact in sorted(artifacts, key=lambda item: item.artifact_id):
        weight = profile.weights.get(artifact.kind, 0.0)
        if weight <= 0:
            continue
        if not profile.min_difficulty <= artifact.difficulty <= profile.max_difficulty:
            continue
        if profile.accepted_tags and not profile.accepted_tags.intersection(artifact.root_cause_tags):
            continue
        selected.append((artifact, weight))
    return selected


# {
#   "責務": {"dump_artifacts": "成果物の一覧を、1 行 1 件の JSON 行（JSON Lines）の文字列にする"},
#   "処理": ["各成果物を検査する", "キーを整列した JSON にして 1 行ずつ連結する"],
#   "引数": {"artifacts": "TrainingCenterArtifact の一覧"},
#   "戻り値": {"text": "JSON Lines の文字列（末尾に改行）"},
#   "エラー": {"ExchangeError": "検査に失敗する成果物があるとき"}
# }
def dump_artifacts(artifacts: Sequence[TrainingCenterArtifact]) -> str:
    lines = []
    for artifact in artifacts:
        validate_artifact(artifact)
        data = {
            "artifact_id": artifact.artifact_id,
            "kind": artifact.kind,
            "source_ai": artifact.source_ai,
            "source_version": artifact.source_version,
            "difficulty": artifact.difficulty,
            "root_cause_tags": list(artifact.root_cause_tags),
            "payload": dict(artifact.payload),
            "provenance": dict(artifact.provenance),
        }
        lines.append(json.dumps(data, ensure_ascii=False, sort_keys=True))
    return "".join(line + "\n" for line in lines)


# {
#   "責務": {"load_artifacts": "JSON Lines の文字列から成果物の一覧を読む"},
#   "処理": ["空でない行ごとに JSON として読む", "項目を成果物へ写す", "validate_artifact で検査する"],
#   "引数": {"text": "JSON Lines の文字列"},
#   "戻り値": {"artifacts": "検査を通った TrainingCenterArtifact の一覧"},
#   "エラー": {"ExchangeError": "JSON の行が壊れている、または項目が不足・不正なとき（行番号を含む）"}
# }
def load_artifacts(text: str) -> list[TrainingCenterArtifact]:
    artifacts: list[TrainingCenterArtifact] = []
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        try:
            data = json.loads(line)
            artifact = TrainingCenterArtifact(
                artifact_id=data["artifact_id"],
                kind=data["kind"],
                source_ai=data["source_ai"],
                source_version=data["source_version"],
                difficulty=data["difficulty"],
                root_cause_tags=tuple(data["root_cause_tags"]),
                payload=data["payload"],
                provenance=data["provenance"],
            )
        except (json.JSONDecodeError, KeyError, TypeError) as error:
            raise ExchangeError(f"{number} 行目を成果物として読めません") from error
        artifacts.append(validate_artifact(artifact))
    return artifacts


# {
#   "責務": {"SageExpertRequest": "賢者メリースライムが Expert に送る問い合わせ（局面と候補手）を保持する"},
#   "フィールド": {
#     "position_key": "問い合わせる局面の文字列（SFEN 相当）",
#     "candidate_moves": "賢者メリースライムが候補にしている手の一覧"
#   }
# }
@dataclass(frozen=True)
class SageExpertRequest:
    position_key: str
    candidate_moves: tuple[str, ...]


# {
#   "責務": {"SageExpertResponse": "ライムちゃんが賢者メリースライムへ返す応答を保持する"},
#   "フィールド": {
#     "failure_similarity": "現在の局面と、過去の失敗の類似度（0 から 1）",
#     "known_weakness_signatures": "既知の弱点の分類の一覧",
#     "adversarial_candidates": "敵対的な候補（反例）の一覧",
#     "hard_position_confidence": "難しい局面としての確信度（0 から 1）",
#     "regression_warnings": "回帰の警告の一覧"
#   }
# }
@dataclass(frozen=True)
class SageExpertResponse:
    failure_similarity: float
    known_weakness_signatures: tuple[str, ...]
    adversarial_candidates: tuple[str, ...]
    hard_position_confidence: float
    regression_warnings: tuple[str, ...]


# {
#   "責務": {"answer_sage_request": "失敗の蓄積から、賢者メリースライムへの応答を作る"},
#   "処理": [
#     "類似度を求め、0 より大きい失敗だけを対象にする",
#     "対象の分類を既知の弱点として整列して集める",
#     "対象の反例を敵対的な候補として集める",
#     "対象の最大の確信度を難しい局面の確信度とする",
#     "対象のうち克服済み（回帰集合）のものを回帰の警告にする"
#   ],
#   "引数": {
#     "request": "SageExpertRequest",
#     "failures": "ライムちゃんが持つ FailureRecord の一覧",
#     "regression_ids": "回帰集合（克服済み）の失敗 ID の集合",
#     "similarity": "2 つの局面の類似度を返す関数（省略時は一致なら 1、違えば 0）"
#   },
#   "戻り値": {"response": "SageExpertResponse"},
#   "エラー": {"ExchangeError": "類似度が 0 から 1 の有限な数でないとき"}
# }
def answer_sage_request(
    request: SageExpertRequest,
    failures: Sequence[FailureRecord],
    regression_ids: set[str],
    similarity: Callable[[str, str], float] | None = None,
) -> SageExpertResponse:
    def default_similarity(left: str, right: str) -> float:
        return 1.0 if left == right else 0.0

    measure = similarity or default_similarity
    matched: list[tuple[float, FailureRecord]] = []
    for record in failures:
        value = measure(request.position_key, record.state)
        if not math.isfinite(value) or not 0 <= value <= 1:
            raise ExchangeError("類似度は 0 から 1 の有限な数で返してください")
        if value > 0:
            matched.append((value, record))
    best = max((value for value, _record in matched), default=0.0)
    return SageExpertResponse(
        failure_similarity=best,
        known_weakness_signatures=tuple(sorted({tag for _value, record in matched for tag in record.root_cause_tags})),
        adversarial_candidates=tuple(sorted({record.counterexample for _value, record in matched if record.counterexample})),
        hard_position_confidence=max((record.confidence_at_failure for _value, record in matched), default=0.0),
        regression_warnings=tuple(
            sorted(f"regression:{record.failure_id}" for _value, record in matched if record.failure_id in regression_ids)
        ),
    )


# {
#   "責務": {"failure_from_sage": "賢者メリースライムの失敗の記録を、ライムちゃんの FailureRecord にする"},
#   "処理": ["由来が sage であることを検査する", "from_dict で項目を検査しながら作る"],
#   "引数": {"data": "賢者メリースライムの失敗（FailureRecord と同じ項目の辞書、source は sage）"},
#   "戻り値": {"record": "検査済みの FailureRecord"},
#   "エラー": {"ExchangeError": "由来が sage でないとき", "FailureRecordError": "項目が不正なとき（schema の検査）"}
# }
def failure_from_sage(data: Mapping[str, Any]) -> FailureRecord:
    if data.get("source") != "sage":
        raise ExchangeError("賢者メリースライム由来の失敗は source を sage にしてください")
    return from_dict(data)
