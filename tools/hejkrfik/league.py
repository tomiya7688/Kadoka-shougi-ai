#!/usr/bin/env python3
"""あなたはhejkrfikfですか？（#322）の AI Pool / League 登録、履歴チェックポイント、Expert 応答の I/F（標準ライブラリ中心）。

公式版、Pure 版（pure_sequential_accept_reject_v1）、学習済みの履歴チェックポイントを
PARTICIPANT_REGISTRY_V1 の個体 ID 規則で登録し、kadoka.participant_registry.v1 の tab 区切り文書を作る。
Expert は賢者メリースライム側の応答を検証し、判定器の証拠として取り込む口を持つ。
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import dataclass
from typing import Any, Optional, Sequence

REGISTRY_HEADER = "kadoka.participant_registry.v1"
KINDS = ("classical", "external", "experimental")
LAYERS = ("raw", "integrated", "full")
REQUIRED_EXPERT_FIELDS = (
    "selected_move",
    "question_sequence",
    "accept_probabilities",
    "rejected_candidates",
    "stop_reason",
    "question_count",
    "order_method",
    "is_fallback",
)


# {
#   "責務": {"config_hash": "設定 dict を正規化 JSON にして sha256 の config_hash を作る"},
#   "処理": ["キーを UTF-8 の辞書順に並べる", "空白の無い JSON にする", "sha256: 接頭辞つきの小文字 16 進数にする"],
#   "引数": {"config": "設定の dict（値は文字列か数）"},
#   "戻り値": "sha256:<64 桁> の文字列",
#   "副作用": ["なし"],
#   "補足": ["KADOKA_BEST_MANIFEST_V1 と同じ byte 規則"]
# }
def config_hash(config: dict) -> str:
    text = json.dumps(config, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return "sha256:" + hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"Participant": "AI Pool / League に登録する個体を表す（PARTICIPANT_REGISTRY_V1 の field）"},
#   "処理": ["field の値の範囲を検査する", "個体 ID を 8 つの値から計算する"],
#   "フィールド": {
#     "kind": "classical、external、experimental のいずれか",
#     "family": "系列を示す ASCII token",
#     "layer": "raw、integrated、full のいずれか",
#     "model_id": "モデルの ID",
#     "model_version": "モデルの版（学習済みなら params の digest）",
#     "search_config_hash": "探索設定の config_hash",
#     "orchestrator_config_hash": "orchestrator 設定の config_hash",
#     "time_control_config_hash": "時間制御設定の config_hash"
#   },
#   "補足": ["同じ技法でも判定器・時間・設定が違えば別の個体になる"]
# }
@dataclass(frozen=True)
class Participant:
    kind: str
    family: str
    layer: str
    model_id: str
    model_version: str
    search_config_hash: str
    orchestrator_config_hash: str
    time_control_config_hash: str

    # {
    #   "責務": {"participant_id": "8 つの値から sha256 の個体 ID を作る"},
    #   "処理": ["PARTICIPANT_REGISTRY_V1 の 8 キーの辞書を作る", "config_hash と同じ規則で ID を求める"],
    #   "引数": {},
    #   "戻り値": "sha256:<64 桁> の文字列",
    #   "副作用": ["なし"]
    # }
    def participant_id(self) -> str:
        return config_hash(
            {
                "family": self.family,
                "kind": self.kind,
                "layer": self.layer,
                "model_id": self.model_id,
                "model_version": self.model_version,
                "orchestrator_config_hash": self.orchestrator_config_hash,
                "search_config_hash": self.search_config_hash,
                "time_control_config_hash": self.time_control_config_hash,
            }
        )


# {
#   "責務": {"validate_participant": "個体の field が登録できる値かを確かめる"},
#   "処理": ["kind と layer が許された値か確かめる", "hash が sha256 の形か確かめる", "tab と改行を含まないか確かめる"],
#   "引数": {"participant": "Participant"},
#   "戻り値": "不正な項目名の list（空なら登録できる）",
#   "副作用": ["なし"]
# }
def validate_participant(participant: Participant) -> list[str]:
    problems = []
    if participant.kind not in KINDS:
        problems.append("kind")
    if participant.layer not in LAYERS:
        problems.append("layer")
    for name in ("family", "model_id", "model_version"):
        value = getattr(participant, name)
        if not value or any(ch in value for ch in "\t\n\r") or not value.isascii():
            problems.append(name)
    for name in ("search_config_hash", "orchestrator_config_hash", "time_control_config_hash"):
        value = getattr(participant, name)
        if not (value.startswith("sha256:") and len(value) == 71):
            problems.append(name)
    return problems


# {
#   "責務": {"registry_document": "個体の列を kadoka.participant_registry.v1 の文書にする"},
#   "処理": ["不正な個体があれば例外にする", "ID 順に並べる", "1 行目を header、以後を tab 区切りの 9 field にする"],
#   "引数": {"participants": "Participant の list"},
#   "戻り値": "UTF-8 の文書（文字列）",
#   "エラー": ["不正な個体は ValueError"],
#   "副作用": ["なし"]
# }
def registry_document(participants: Sequence[Participant]) -> str:
    rows = []
    for participant in participants:
        problems = validate_participant(participant)
        if problems:
            raise ValueError(f"登録できない個体です: {problems}")
        rows.append(
            "\t".join(
                [
                    participant.participant_id(),
                    participant.kind,
                    participant.family,
                    participant.layer,
                    participant.model_id,
                    participant.model_version,
                    participant.search_config_hash,
                    participant.orchestrator_config_hash,
                    participant.time_control_config_hash,
                ]
            )
        )
    rows.sort()
    return "\n".join([REGISTRY_HEADER, *rows]) + "\n"


# {
#   "責務": {"hejkrfik_participants": "公式版、Pure 版、学習済みの履歴版の個体を作る"},
#   "処理": ["公式版は family hejkrfik、Pure 版は family pure_sequential_accept_reject_v1 にする", "履歴版は各チェックポイントの digest を model_version にする", "設定は hash にして登録する"],
#   "引数": {
#     "search_config": "探索・選択設定の dict",
#     "time_control_config": "時間制御の dict",
#     "checkpoints": "(model_version の digest, 記録名) の list（空可）"
#   },
#   "戻り値": "Participant の list（公式、Pure、履歴の順）",
#   "副作用": ["なし"],
#   "補足": ["公式名は表示用で、個体 ID は機械名と hash から作る（#322）"]
# }
def hejkrfik_participants(
    search_config: dict,
    time_control_config: dict,
    checkpoints: Sequence[tuple[str, str]] = (),
) -> list[Participant]:
    search_hash = config_hash(search_config)
    time_hash = config_hash(time_control_config)
    orchestrator_hash = config_hash({"orchestrator": "sequential_accept_reject_v1"})
    participants = [
        Participant("experimental", "hejkrfik", "full", "hejkrfik_official_v1", "1",
                    search_hash, orchestrator_hash, time_hash),
        Participant("experimental", "pure_sequential_accept_reject_v1", "full",
                    "pure_sequential_accept_reject_v1", "1", search_hash, orchestrator_hash, time_hash),
    ]
    for digest, _name in checkpoints:  # 記録名は表示用で、個体 ID には入れない（#322）
        participants.append(
            Participant("experimental", "hejkrfik_history", "full", "hejkrfik_accept_mlp_v1",
                        digest, search_hash, orchestrator_hash, time_hash)
        )
    return participants


# {
#   "責務": {"save_historical_checkpoint": "学習済み判定器の checkpoint を learning_core の形式で保存し、digest を返す"},
#   "処理": ["learning_core の Device を解決する", "params の digest を求める", "checkpoint を保存する"],
#   "引数": {"path": "保存先", "net": "torch の判定器", "device": "要求デバイス", "meta": "記録する情報の dict"},
#   "戻り値": "params の digest（文字列）",
#   "副作用": ["ファイルを書く"],
#   "エラー": ["torch が無い時は RuntimeError"]
# }
def save_historical_checkpoint(path: Any, net: Any, device: Optional[str], meta: dict) -> str:
    from pathlib import Path

    from learning_core.device import resolve_device
    from learning_core.trainer import params_digest, save_checkpoint

    resolved = resolve_device(device)
    optimizer = resolved.torch.optim.Adam(net.parameters(), lr=0.0)
    digest = "sha256:" + params_digest(net)  # learning_core は接頭辞なしの hex を返すため揃える
    save_checkpoint(Path(path), resolved, net, optimizer, {**meta, "params_digest": digest, "issue": "#322"})
    return digest


# {
#   "責務": {"validate_expert_reply": "賢者メリースライム Expert の応答が必要な field を持つか確かめる"},
#   "処理": ["必須 field の有無を確かめる", "確率の list が 0 から 1 の数か確かめる", "質問数と質問列の長さが一致するか確かめる"],
#   "引数": {"reply": "Expert の応答 dict"},
#   "戻り値": "不足・不正な項目名の list（空なら有効）",
#   "副作用": ["なし"]
# }
def validate_expert_reply(reply: dict) -> list[str]:
    problems = [name for name in REQUIRED_EXPERT_FIELDS if name not in reply]
    if problems:
        return problems
    probabilities = reply["accept_probabilities"]
    if not all(isinstance(p, (int, float)) and 0.0 <= p <= 1.0 for p in probabilities):
        problems.append("accept_probabilities")
    if reply["question_count"] != len(reply["question_sequence"]):
        problems.append("question_count")
    return problems


# {
#   "責務": {"expert_evidence": "Expert 応答から、候補ごとの証拠（P(YES) の参考値）を取り出す"},
#   "処理": ["候補の正準ラベルと質問列を対応させる", "対応する確率を辞書にする"],
#   "引数": {"reply": "検証済みの Expert 応答 dict"},
#   "戻り値": "候補ラベルから P(YES) への dict",
#   "副作用": ["なし"],
#   "補足": ["Expert が質問しなかった候補の証拠は無い（辞書に含めない）"]
# }
def expert_evidence(reply: dict) -> dict:
    return dict(zip(reply["question_sequence"], reply["accept_probabilities"]))


# {
#   "責務": {"EvidenceAcceptModel": "Expert の証拠を混ぜた判定器（任意の search evidence）"},
#   "処理": ["証拠があれば基礎判定器との重み付き平均を返す", "無ければ基礎判定器の値を返す"],
#   "フィールド": {"base": "基礎の判定器", "evidence": "候補ラベルから P(YES) への dict", "weight": "証拠の重み"},
#   "補足": ["重み 0.5 は仮の値 #322（依存: #16 の実 Expert 接続後に実測する）"]
# }
@dataclass(frozen=True)
class EvidenceAcceptModel:
    base: Any
    evidence: dict
    weight: float = 0.5  # 仮の値 #322

    # {
    #   "責務": {"accept_value": "基礎の判定値と証拠を混ぜた P(YES) を返す"},
    #   "引数": {"ctx": "QuestionContext"},
    #   "戻り値": "float",
    #   "副作用": ["なし"]
    # }
    def accept_value(self, ctx: Any) -> float:
        value = self.base.accept_value(ctx)
        label = ctx.move.label()
        if label not in self.evidence:
            return value
        return (1 - self.weight) * value + self.weight * self.evidence[label]
