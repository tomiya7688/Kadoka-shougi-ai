"""ライムちゃんの checkpoint の版管理と、変更履歴・ablation の記録を行う（Issue #310）。"""

from __future__ import annotations

import hashlib
import json
import math
from dataclasses import dataclass, field
from typing import Any, Mapping


# {
#   "責務": {"CheckpointVersionError": "版の記録に不正があることを示す例外"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"CheckpointVersionError": "親の版が無い、ablation の値が不正などのとき送出される"}
# }
class CheckpointVersionError(ValueError):
    pass


# {
#   "責務": {"config_hash": "設定を正規化した JSON の sha256 を返し、同じ設定から同じ識別子を得る"},
#   "処理": ["キーを整列した JSON 文字列にする", "UTF-8 にして sha256 を計算する"],
#   "引数": {"config": "JSON にできる設定の辞書"},
#   "戻り値": {"hash": "sha256:<16進数> の文字列"},
#   "エラー": {"CheckpointVersionError": "JSON にできない値を含むとき"}
# }
def config_hash(config: Mapping[str, Any]) -> str:
    try:
        text = json.dumps(config, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    except (TypeError, ValueError) as error:
        raise CheckpointVersionError("設定は JSON にできる値で指定してください") from error
    return "sha256:" + hashlib.sha256(text.encode("utf-8")).hexdigest()


# {
#   "責務": {"CheckpointVersion": "ライムちゃんの 1 版の記録（親、設定の識別子、変更、ablation）を保持する"},
#   "フィールド": {
#     "version": "1 から始まる版番号",
#     "parent_version": "親の版番号（初版は None）",
#     "config_hash": "設定の識別子",
#     "changes": "この版で変えた内容の説明",
#     "ablation": "変えた要素ごとの指標の差（要素名から差へ）"
#   },
#   "補足": ["model や search の構成を変えた版には changes を必ず書く（Issue #310 の「変更履歴・ablation」）"]
# }
@dataclass
class CheckpointVersion:
    version: int
    parent_version: int | None
    config_hash: str
    changes: list[str]
    ablation: dict[str, float] = field(default_factory=dict)


# {
#   "責務": {"CheckpointLedger": "版の系譜を保持し、版の追加と ablation の記録を行う"},
#   "フィールド": {"_versions": "版番号から CheckpointVersion への対応"},
#   "副作用": ["append と record_ablation は内部の記録を変更する"]
# }
class CheckpointLedger:
    def __init__(self) -> None:
        self._versions: dict[int, CheckpointVersion] = {}

    # {
    #   "責務": {"append": "設定と変更内容を新しい版として記録する"},
    #   "処理": ["親が指定されたら存在するか検査する", "次の版番号を決める", "設定の識別子を計算して記録する"],
    #   "引数": {
    #     "config": "設定の辞書",
    #     "changes": "変更内容の説明（1 つ以上）",
    #     "parent_version": "親の版番号。初版は None"
    #   },
    #   "戻り値": {"record": "追加された CheckpointVersion"},
    #   "副作用": ["版の一覧に 1 件追加する"],
    #   "エラー": {"CheckpointVersionError": "親の版が無い、または変更内容が空のとき"}
    # }
    def append(self, config: Mapping[str, Any], changes: list[str], parent_version: int | None = None) -> CheckpointVersion:
        if not changes or not all(isinstance(text, str) and text.strip() for text in changes):
            raise CheckpointVersionError("変更内容は空でない文字列を 1 つ以上書いてください")
        if parent_version is not None and parent_version not in self._versions:
            raise CheckpointVersionError(f"親の版が存在しません: {parent_version}")
        number = len(self._versions) + 1
        record = CheckpointVersion(
            version=number,
            parent_version=parent_version,
            config_hash=config_hash(config),
            changes=list(changes),
        )
        self._versions[number] = record
        return record

    # {
    #   "責務": {"record_ablation": "版に、要素を外したときの指標の差を記録する"},
    #   "処理": ["版が存在するか検査する", "差が有限な数か検査する", "要素名ごとに差を書く"],
    #   "引数": {"version": "版番号", "element": "外した要素の名前", "delta": "指標の差（外した版 − 元の版）"},
    #   "戻り値": {},
    #   "副作用": ["版の ablation に 1 件書き込む"],
    #   "エラー": {"CheckpointVersionError": "版が無い、要素名が空、差が有限でないとき"}
    # }
    def record_ablation(self, version: int, element: str, delta: float) -> None:
        if version not in self._versions:
            raise CheckpointVersionError(f"版が存在しません: {version}")
        if not element.strip():
            raise CheckpointVersionError("要素名は空にできません")
        if isinstance(delta, bool) or not isinstance(delta, (int, float)) or not math.isfinite(delta):
            raise CheckpointVersionError("差は有限な数で指定してください")
        self._versions[version].ablation[element] = float(delta)

    # {
    #   "責務": {"lineage": "版から初版までの系譜を、古い順に返す"},
    #   "処理": ["版から親をたどる", "初版まで集めて反転する"],
    #   "引数": {"version": "系譜を知りたい版番号"},
    #   "戻り値": {"versions": "初版から指定版までの CheckpointVersion の一覧"},
    #   "エラー": {"CheckpointVersionError": "版が無いとき"}
    # }
    def lineage(self, version: int) -> list[CheckpointVersion]:
        if version not in self._versions:
            raise CheckpointVersionError(f"版が存在しません: {version}")
        chain: list[CheckpointVersion] = []
        current: int | None = version
        while current is not None:
            record = self._versions[current]
            chain.append(record)
            current = record.parent_version
        return list(reversed(chain))
