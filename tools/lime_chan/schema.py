"""トレーニングセンターのライムちゃん（#310）の失敗記録の型、分類、状態遷移を定める。"""

from __future__ import annotations

import json
import math
from dataclasses import MISSING, dataclass, field, fields
from typing import Any, Iterable, Mapping

# 公式 AI の ID と正式名（Issue #310 の正式名）。
AI_ID = "lime_chan"
AI_NAME = "トレーニングセンターのライムちゃん"
ISSUE_NUMBER = 310

# 汎用の失敗駆動 Preset の ID の接頭辞（Issue #302）。ライムちゃんはこれを組み合わせて使い、Preset の実装には依存しない。
GENERIC_PRESET_PREFIX = "preset.failure_driven."

# 失敗の既定の分類（Issue #310 の Failure taxonomy の最低限）。ゲーム固有の分類は extra_tags で足す。
BASE_TAXONOMY = (
    "tactical_oversight",
    "horizon_search",
    "evaluation_error",
    "move_ordering_budget",
    "opening_weakness",
    "endgame_weakness",
    "time_management",
    "uncertainty_calibration",
    "opponent_exploit",
    "distribution_shift",
    "representation",
    "catastrophic_regression",
)

# 失敗記録の所属（学習・未見・回帰の3分割。Issue #310 の Dataset schema）。
SPLITS = ("training", "heldout", "regression")

# 克服の状態（Issue #310 の resolved / unresolved / reopened）。
STATUSES = ("unresolved", "resolved", "reopened")

# 失敗記録の由来。
SOURCES = ("self_play", "league", "benchmark", "sage", "generated", "external")


# {
#   "責務": {"FailureRecordError": "失敗記録の検査に失敗したことを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"FailureRecordError": "必須項目の欠落、範囲外の値、未知の分類を検出したとき送出される"}
# }
class FailureRecordError(ValueError):
    pass


# {
#   "責務": {"FailureRecord": "1 局面の失敗を、再現と学習に必要な情報とともに保持する"},
#   "フィールド": {
#     "failure_id": "失敗の一意な ID",
#     "game": "ゲーム名（例: shogi）",
#     "ply": "失敗局面の手数",
#     "state": "局面の正規化された文字列（SFEN 相当）",
#     "actual_move": "実際に指した手",
#     "result": "対局の結果（win / loss / draw など）",
#     "severity": "深刻度 0 から 1",
#     "confidence_at_failure": "失敗時の自分の確信度 0 から 1",
#     "root_cause_tags": "根本原因の候補の分類",
#     "source": "由来（SOURCES のいずれか）",
#     "source_model": "モデル・設定・checkpoint の識別子",
#     "split": "training / heldout / regression",
#     "status": "unresolved / resolved / reopened",
#     "cluster_id": "失敗のクラスタ ID（未割当なら None）",
#     "stronger_alternatives": "より良い候補手の一覧",
#     "counterexample": "反例（反証となる局面や手の ID、無ければ None）",
#     "disagreement": "複数の評価器の割れ具合 0 から 1",
#     "earliest_detectable_mistake": "最初に検出できた悪手の手数（無ければ None）",
#     "mutation_parent": "変種の親の failure_id（無ければ None）",
#     "difficulty": "難易度（0 以上の整数）",
#     "judge_id": "判定元の ID（無ければ None）",
#     "reproduction": "再現条件（予算・seed・版など）",
#     "provenance": "生成や採集の由来の記録"
#   },
#   "補足": ["フィールドは凍結され、変更は新しい記録を作って行う", "値の検査は validate_record で行う"]
# }
@dataclass(frozen=True)
class FailureRecord:
    failure_id: str
    game: str
    ply: int
    state: str
    actual_move: str
    result: str
    severity: float
    confidence_at_failure: float
    root_cause_tags: tuple[str, ...]
    source: str
    source_model: str
    split: str
    status: str
    cluster_id: str | None = None
    stronger_alternatives: tuple[str, ...] = ()
    counterexample: str | None = None
    disagreement: float = 0.0
    earliest_detectable_mistake: int | None = None
    mutation_parent: str | None = None
    difficulty: int = 0
    judge_id: str | None = None
    reproduction: Mapping[str, Any] = field(default_factory=dict)
    provenance: Mapping[str, Any] = field(default_factory=dict)


# {
#   "責務": {"allowed_tags": "使える根本原因の分類の集合を作る"},
#   "処理": ["基本の分類を集める", "extra_tags の各ゲームの分類を加える"],
#   "引数": {"extra_tags": "ゲーム名から分類の一覧への対応。省略可"},
#   "戻り値": {"tags": "使える分類名の集合"},
#   "補足": ["ゲーム固有の分類は、ここへ渡して追加する（既定では追加しない）"]
# }
def allowed_tags(extra_tags: Mapping[str, Iterable[str]] | None = None) -> set[str]:
    tags = set(BASE_TAXONOMY)
    if extra_tags:
        for names in extra_tags.values():
            tags.update(names)
    return tags


# {
#   "責務": {"_require_text": "空でない文字列の項目を検査する"},
#   "処理": ["文字列か検査する", "前後の空白を除いて空でないか検査する"],
#   "引数": {"name": "項目名", "value": "検査する値"},
#   "戻り値": {},
#   "エラー": {"FailureRecordError": "文字列でない、または空のとき"}
# }
def _require_text(name: str, value: Any) -> None:
    if not isinstance(value, str) or not value.strip():
        raise FailureRecordError(f"{name} は空でない文字列で指定してください")


# {
#   "責務": {"_require_unit": "0 以上 1 以下の有限な数の項目を検査する"},
#   "処理": ["数か検査する（bool は除く）", "有限か検査する", "0 から 1 の範囲か検査する"],
#   "引数": {"name": "項目名", "value": "検査する値"},
#   "戻り値": {},
#   "エラー": {"FailureRecordError": "数でない、有限でない、範囲外のとき"}
# }
def _require_unit(name: str, value: Any) -> None:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise FailureRecordError(f"{name} は有限な数で指定してください")
    if not 0 <= value <= 1:
        raise FailureRecordError(f"{name} は 0 以上 1 以下で指定してください")


# {
#   "責務": {"validate_record": "失敗記録の全項目を検査する"},
#   "処理": [
#     "文字列項目が空でないか検査する",
#     "数の項目の範囲を検査する",
#     "分類が空でなく、使える分類だけか検査する",
#     "split・status・source が決められた値か検査する",
#     "手数と難易度が整数で、手数が検出手数以上か検査する",
#     "reproduction と provenance が JSON にできるか検査する"
#   ],
#   "引数": {"record": "検査する FailureRecord", "extra_tags": "ゲーム固有の分類（allowed_tags に渡す形）"},
#   "戻り値": {"record": "検査を通った同じ記録"},
#   "エラー": {"FailureRecordError": "どれかの項目が不正なとき"}
# }
def validate_record(record: FailureRecord, extra_tags: Mapping[str, Iterable[str]] | None = None) -> FailureRecord:
    for name in ("failure_id", "game", "state", "actual_move", "result", "source_model"):
        _require_text(name, getattr(record, name))
    if isinstance(record.ply, bool) or not isinstance(record.ply, int) or record.ply < 0:
        raise FailureRecordError("ply は 0 以上の整数で指定してください")
    _require_unit("severity", record.severity)
    _require_unit("confidence_at_failure", record.confidence_at_failure)
    _require_unit("disagreement", record.disagreement)
    if not record.root_cause_tags:
        raise FailureRecordError("root_cause_tags は 1 つ以上必要です（分類できない場合は evaluation_error など候補を置く）")
    known = allowed_tags(extra_tags)
    for tag in record.root_cause_tags:
        if tag not in known:
            raise FailureRecordError(f"未知の根本原因の分類です: {tag}")
    if record.split not in SPLITS:
        raise FailureRecordError(f"split は {SPLITS} のいずれかで指定してください")
    if record.status not in STATUSES:
        raise FailureRecordError(f"status は {STATUSES} のいずれかで指定してください")
    if record.source not in SOURCES:
        raise FailureRecordError(f"source は {SOURCES} のいずれかで指定してください")
    if isinstance(record.difficulty, bool) or not isinstance(record.difficulty, int) or record.difficulty < 0:
        raise FailureRecordError("difficulty は 0 以上の整数で指定してください")
    if record.earliest_detectable_mistake is not None:
        mistake = record.earliest_detectable_mistake
        if isinstance(mistake, bool) or not isinstance(mistake, int) or not 0 <= mistake <= record.ply:
            raise FailureRecordError("earliest_detectable_mistake は 0 以上、ply 以下の整数で指定してください")
    try:
        json.dumps({"r": record.reproduction, "p": record.provenance}, ensure_ascii=False, sort_keys=True)
    except (TypeError, ValueError) as error:
        raise FailureRecordError("reproduction と provenance は JSON にできる値で指定してください") from error
    return record


# {
#   "責務": {"to_dict": "失敗記録を JSON にできる辞書へ変換する"},
#   "処理": ["各フィールドを辞書へ写す", "タプルをリストに変える"],
#   "引数": {"record": "変換する FailureRecord"},
#   "戻り値": {"data": "JSON にできる辞書"},
#   "補足": ["読み込みは from_dict で行い、検査を通す"]
# }
def to_dict(record: FailureRecord) -> dict[str, Any]:
    data: dict[str, Any] = {}
    for name in record.__dataclass_fields__:
        value = getattr(record, name)
        if isinstance(value, tuple):
            value = list(value)
        elif isinstance(value, Mapping):
            value = dict(value)
        data[name] = value
    return data


# {
#   "責務": {"from_dict": "辞書から失敗記録を作り、検査する"},
#   "処理": ["既知のフィールドだけを取り出す", "リストをタプルに変える", "validate_record で検査する"],
#   "引数": {"data": "to_dict の形の辞書", "extra_tags": "ゲーム固有の分類"},
#   "戻り値": {"record": "検査済みの FailureRecord"},
#   "エラー": {"FailureRecordError": "項目の欠落・不正があるとき"}
# }
def from_dict(data: Mapping[str, Any], extra_tags: Mapping[str, Iterable[str]] | None = None) -> FailureRecord:
    # 既定値を持たない項目が無ければ欠落として扱う。
    absent = [
        spec.name
        for spec in fields(FailureRecord)
        if spec.default is MISSING and spec.default_factory is MISSING and spec.name not in data
    ]
    if absent:
        raise FailureRecordError(f"必須項目がありません: {absent}")
    kwargs: dict[str, Any] = {}
    for name in FailureRecord.__dataclass_fields__:
        if name in data:
            value = data[name]
            # JSON のリストは、記録の型に合わせてタプルにする。
            if name in ("root_cause_tags", "stronger_alternatives"):
                if not isinstance(value, list):
                    raise FailureRecordError(f"{name} はリストで指定してください")
                value = tuple(value)
            kwargs[name] = value
    try:
        record = FailureRecord(**kwargs)
    except TypeError as error:
        raise FailureRecordError(str(error)) from error
    return validate_record(record, extra_tags)


# {
#   "責務": {"transition_status": "克服の状態を、検査結果の出来事に応じて遷移させる"},
#   "処理": [
#     "新規の失敗は unresolved にする",
#     "検査に通ると resolved にする",
#     "resolved の失敗が再び失敗すると reopened にする",
#     "それ以外は現在の状態を保つ"
#   ],
#   "引数": {"current": "現在の状態", "event": "new / pass / fail のいずれか"},
#   "戻り値": {"status": "遷移後の状態"},
#   "エラー": {"FailureRecordError": "未知の状態または出来事のとき"}
# }
def transition_status(current: str | None, event: str) -> str:
    if event not in ("new", "pass", "fail"):
        raise FailureRecordError("event は new / pass / fail のいずれかで指定してください")
    if current is not None and current not in STATUSES:
        raise FailureRecordError(f"未知の状態です: {current}")
    if event == "new":
        return "unresolved"
    if event == "pass":
        return "resolved"
    if current == "resolved":
        return "reopened"
    return current or "unresolved"
