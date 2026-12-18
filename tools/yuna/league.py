"""AI Pool / League 登録: ユナを競技個体 Registry（kadoka.participant_registry.v1）へ登録する（Issue #316）。

個体 ID は tools/kadoka_best の participant_id と同じ規則（canonical JSON の SHA-256）で作ります。
登録は冪等です。同じ個体を 2 回登録しても行は増えません。
"""

from __future__ import annotations

import os
from pathlib import Path
from typing import Dict, List

from .config import YunaManifest, config_hash

HEADER = "kadoka.participant_registry.v1"


# {
#   "責務": {"participant_fields": "マニフェストから Registry の 1 行分の項目を作る"},
#   "処理": ["設定 hash を計算し、ID を Registry と同じ規則で作る"],
#   "引数": {"manifest": "YunaManifest"},
#   "戻り値": {"fields": "項目名から値への辞書（id を含む）"}
# }
def participant_fields(manifest: YunaManifest) -> Dict[str, str]:
    search = config_hash(manifest.data["search"])
    orchestrator = config_hash(manifest.data["orchestrator"])
    time_control = config_hash(manifest.data["time_control"])
    identity = {
        "family": manifest.family,
        "kind": manifest.kind,
        "layer": manifest.layer,
        "model_id": manifest.model_id,
        "model_version": manifest.model_version,
        "orchestrator_config_hash": orchestrator,
        "search_config_hash": search,
        "time_control_config_hash": time_control,
    }
    return {
        "id": config_hash(identity),
        "kind": manifest.kind,
        "family": manifest.family,
        "layer": manifest.layer,
        "model_id": manifest.model_id,
        "model_version": manifest.model_version,
        "search_config_hash": search,
        "orchestrator_config_hash": orchestrator,
        "time_control_config_hash": time_control,
    }


# {
#   "責務": {"register_participant": "ユナを Registry ファイルへ冪等に登録する"},
#   "処理": [
#     "無ければ header 付きで作る",
#     "ID が既にあれば何もしない",
#     "無ければ tab 区切りの行を末尾へ足し、一時ファイル経由で置き換える"
#   ],
#   "引数": {"registry_path": "Registry ファイルのパス", "manifest": "YunaManifest"},
#   "戻り値": {"added": "今回新しく追加したら true"},
#   "副作用": ["registry_path を書く"],
#   "エラー": {"ValueError": "既存ファイルの header が未知"}
# }
def register_participant(registry_path: Path, manifest: YunaManifest) -> bool:
    fields = participant_fields(manifest)
    path = Path(registry_path)
    lines: List[str] = []
    if path.exists():
        lines = path.read_text(encoding="utf-8").splitlines()
        if not lines or lines[0] != HEADER:
            raise ValueError("未知の Registry header です")
    else:
        lines = [HEADER]
    if any(line.split("\t", 1)[0] == fields["id"] for line in lines[1:]):
        return False
    row = "\t".join(
        [
            fields["id"],
            fields["kind"],
            fields["family"],
            fields["layer"],
            fields["model_id"],
            fields["model_version"],
            fields["search_config_hash"],
            fields["orchestrator_config_hash"],
            fields["time_control_config_hash"],
        ]
    )
    lines.append(row)
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    os.replace(tmp, path)
    return True


__all__ = ["HEADER", "participant_fields", "register_participant"]
