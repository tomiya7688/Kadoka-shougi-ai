#!/usr/bin/env python3
"""番犬ヌーヌーの外部データ承認の記録（ゲーム非依存、標準ライブラリのみ）。

外部データを専門 Dataset に使うには、人が承認した記録が必要です。
承認は自動で作らず、呼び出し側が ExternalApproval を渡します（#511）。
この部品は territory_dataset（分割 4 の Recipe 本体）に依存しません。
Recipe への接続は、Recipe 本体を main へ取り込んだ後の作業です。
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

# dataset_id をファイル名に使えるかを判定する正規表現（英数字・_・- のみ、1〜64 文字）。
# {
#   "責務": {"_DATASET_ID_PATTERN": "承認の記録のファイル名に使う dataset_id の形式を定める"},
#   "補足": ["パス区切りや空白を含めないことで、保存先の外へ出る書込みを防ぐ"]
# }
_DATASET_ID_PATTERN = re.compile(r"^[A-Za-z0-9_-]{1,64}$")

# 承認者 ID に使えない文字（空白と @。氏名やメールアドレスを入れないための検査）。
# {
#   "責務": {"_APPROVER_FORBIDDEN": "承認者 ID に含めてはいけない文字の集合を表す"},
#   "補足": ["@ を禁止するのは、メールアドレスを ID に入れないため（D-16）"]
# }
_APPROVER_FORBIDDEN = re.compile(r"[\s@]")


# 外部データの承認の記録。承認者の不透明な ID と承認日時を持つ、不変の値。
# {
#   "責務": {"ExternalApproval": "人が行った外部データの承認を、承認者 ID と承認日時で表す"},
#   "フィールド": {
#     "approver_id": "承認者の不透明な ID（空白と @ を含まない）",
#     "approved_at": "タイムゾーン付きの ISO 8601 の日時文字列"
#   },
#   "エラー": {"ValueError": "承認者 ID が空・不正、または承認日時がタイムゾーン無し・不正な時"},
#   "補足": ["既定は承認なし（None）。承認を自動で作る経路は作らない"]
# }
@dataclass(frozen=True)
class ExternalApproval:
    approver_id: str
    approved_at: str

    # {
    #   "責務": {"__post_init__": "承認者 ID と承認日時の形式を検査する"},
    #   "処理": ["承認者 ID が空でなく、空白と @ を含まないか検査する", "承認日時を ISO 8601 として読み、タイムゾーンがあるか検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not isinstance(self.approver_id, str) or not self.approver_id:
            raise ValueError("承認者 ID が空です")
        if _APPROVER_FORBIDDEN.search(self.approver_id):
            raise ValueError("承認者 ID に空白と @ は使えません")
        if not isinstance(self.approved_at, str) or not self.approved_at:
            raise ValueError("承認日時が空です")
        try:
            parsed = datetime.fromisoformat(self.approved_at)
        except ValueError as error:
            raise ValueError("承認日時は ISO 8601 で書きます") from error
        if parsed.tzinfo is None or parsed.utcoffset() is None:
            raise ValueError("承認日時にはタイムゾーンが必要です")


# 承認の記録を辞書にする。保存と検証の共通の形。
# {
#   "責務": {"external_approval_record": "dataset_id と承認の値を、保存用の辞書にする"},
#   "処理": ["dataset_id の形式を検査する", "承認の値を辞書に入れる"],
#   "引数": {
#     "dataset_id": "承認の対象の Dataset の識別子",
#     "approval": "承認の値（ExternalApproval）"
#   },
#   "戻り値": "dataset_id・approver_id・approved_at を持つ辞書",
#   "エラー": {"ValueError": "dataset_id の形式が不正な時、または approval が ExternalApproval でない時"}
# }
def external_approval_record(dataset_id: str, approval: ExternalApproval) -> dict[str, str]:
    _check_dataset_id(dataset_id)
    if not isinstance(approval, ExternalApproval):
        raise ValueError("approval は ExternalApproval である必要があります")
    return {
        "dataset_id": dataset_id,
        "approver_id": approval.approver_id,
        "approved_at": approval.approved_at,
    }


# 承認の記録を <保存先>/<dataset_id>.approval.json に書く。同じ内容は再書込みしない。
# {
#   "責務": {"write_external_approval_record": "外部データの承認の記録を JSON で保存する"},
#   "処理": [
#     "記録の辞書を作る",
#     "同じ名前のファイルが無ければ書く",
#     "同じ名前のファイルが同じ内容なら何もしない",
#     "同じ名前で内容が違えば失敗する（承認の記録は上書きしない）"
#   ],
#   "引数": {
#     "directory": "保存先のディレクトリ（存在しなければ作る）",
#     "dataset_id": "承認の対象の Dataset の識別子",
#     "approval": "承認の値（ExternalApproval）"
#   },
#   "戻り値": "保存したファイルのパス",
#   "エラー": {"ValueError": "入力が不正な時、または既存の記録と内容が違う時"},
#   "副作用": "保存先のディレクトリとファイルを作る"
# }
def write_external_approval_record(directory: Path, dataset_id: str, approval: ExternalApproval) -> Path:
    record = external_approval_record(dataset_id, approval)
    path = Path(directory) / f"{dataset_id}.approval.json"
    text = json.dumps(record, ensure_ascii=False, sort_keys=True, indent=2) + "\n"
    if path.exists():
        if path.read_text(encoding="utf-8") != text:
            raise ValueError("既存の承認の記録と内容が違うため上書きしません")
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


# 保存済みの承認の記録を読む。記録が無ければ None（承認なし）を返す。
# {
#   "責務": {"read_external_approval_record": "保存済みの承認の記録を検査して ExternalApproval に戻す"},
#   "処理": [
#     "dataset_id の形式を検査する",
#     "<保存先>/<dataset_id>.approval.json が無ければ None を返す",
#     "JSON を読み、項目が dataset_id・approver_id・approved_at の 3 つだけか検査する",
#     "記録の dataset_id が引数と一致するか検査する",
#     "承認者 ID と承認日時を ExternalApproval として検査しながら作る"
#   ],
#   "引数": {
#     "directory": "保存先のディレクトリ",
#     "dataset_id": "承認を読む Dataset の識別子"
#   },
#   "戻り値": "承認の値（ExternalApproval）。記録が無ければ None",
#   "エラー": {"ValueError": "形式が不正な時、JSON が壊れている時、dataset_id が一致しない時"},
#   "補足": ["Pool 側は、この戻り値が None なら外部データを使わない（#511、#197 で接続）"]
# }
def read_external_approval_record(directory: Path, dataset_id: str) -> ExternalApproval | None:
    _check_dataset_id(dataset_id)
    path = Path(directory) / f"{dataset_id}.approval.json"
    if not path.exists():
        return None
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict) or set(data) != {"dataset_id", "approver_id", "approved_at"}:
        raise ValueError("承認の記録の項目が不正です")
    if data["dataset_id"] != dataset_id:
        raise ValueError("承認の記録の dataset_id が一致しません")
    return ExternalApproval(approver_id=data["approver_id"], approved_at=data["approved_at"])


# 外部データを含む時に承認があることを要求する。Recipe 作成の前に呼ぶ。
# {
#   "責務": {"require_external_approval": "外部データを含む時は承認の無い作成を拒否する"},
#   "処理": ["外部データを含まなければ何もしない", "外部データを含むのに承認が無ければ失敗する"],
#   "引数": {
#     "includes_external": "外部データを含むか",
#     "approval": "承認の値（無ければ None）"
#   },
#   "戻り値": "なし",
#   "エラー": {"ValueError": "外部データを含むのに承認が無い時"}
# }
def require_external_approval(includes_external: bool, approval: ExternalApproval | None) -> None:
    if includes_external and approval is None:
        raise ValueError("外部データを含むため承認が必要です")


# dataset_id の形式を検査する。ファイル名に使えることを確かめる。
# {
#   "責務": {"_check_dataset_id": "dataset_id が保存に使える形式かを検査する"},
#   "処理": ["文字列であることと、英数字・_・- のみ 1〜64 文字かを検査する"],
#   "引数": {"dataset_id": "検査する識別子"},
#   "戻り値": "なし",
#   "エラー": {"ValueError": "形式が不正な時"}
# }
def _check_dataset_id(dataset_id: str) -> None:
    if not isinstance(dataset_id, str) or not _DATASET_ID_PATTERN.match(dataset_id):
        raise ValueError("dataset_id は英数字・_・- のみの 1〜64 文字です")
