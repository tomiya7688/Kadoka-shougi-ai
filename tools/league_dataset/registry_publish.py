#!/usr/bin/env python3
"""export_games の出力を、kadoka_dataset_publish（C++ の Dataset Registry）へ公開する。

漏洩・系譜の検査と保存形式は Registry が持ちます。ここでは形式を知る取り込み側として、
games.jsonl の行とマニフェストの識別子の対応を検査し、公開の依頼を作ります。
"""

from __future__ import annotations

import json
import subprocess
import tempfile
from pathlib import Path


# {
#   "責務": {"PublishError": "Registry への公開に使う入力の不備や、公開の拒否を示す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"PublishError": "対応の検査や公開 CLI が失敗したとき送出される"}
# }
class PublishError(RuntimeError):
    pass


# {
#   "責務": {"build_request": "games.jsonl とマニフェストから公開の依頼を作る"},
#   "処理": ["games の有無と行数の一致を検査する", "行の moves と識別子を組にする", "出自の項目を写す"],
#   "引数": {"data_directory": "export_games の出力先", "manifest": "export_games のマニフェスト"},
#   "戻り値": {"request": "kadoka_dataset_publish が読む辞書"},
#   "エラー": {"PublishError": "識別子が無い、または行数が合わないとき", "OSError": "games.jsonl が読めないとき"}
# }
def build_request(data_directory: Path, manifest: dict) -> dict:
    shard_name = f"{manifest['dataset_id']}.games.jsonl"
    lines = (data_directory / shard_name).read_text(encoding="utf-8").split("\n")
    rows = [json.loads(line) for line in lines if line]
    identities = manifest.get("games")
    if not isinstance(identities, list) or len(identities) != len(rows):
        raise PublishError("manifest の games が games.jsonl の局数と一致しないため、公開しません")
    keys = (
        "dataset_id", "license", "role", "created_at",
        "generator_model_id", "generator_model_version",
        "opponent_model_id", "opponent_model_version",
    )
    request = {key: manifest.get(key, "") for key in keys}
    request["shard_name"] = shard_name
    request["shard_sha256"] = manifest["games_file_sha256"]
    request["games"] = [dict(identity, moves=row["moves"]) for identity, row in zip(identities, rows)]
    return request


# {
#   "責務": {"publish": "公開 CLI を実行し、この内容が登録されている Dataset ID を返す"},
#   "処理": ["依頼を一時ファイルに書く", "公開 CLI を実行する", "応答の dataset_id を返す"],
#   "引数": {"cli": "kadoka_dataset_publish のパス", "registry_dir": "Registry の保存先", "data_directory": "export_games の出力先", "manifest": "export_games のマニフェスト"},
#   "戻り値": {"dataset_id": "新規公開ならこの ID、同じ内容が公開済みならその ID"},
#   "副作用": {"ファイル": "Registry に manifest を公開する", "プロセス": "公開 CLI を1つ起動する"},
#   "エラー": {"PublishError": "公開が拒否されたとき", "OSError": "CLI を起動できないとき"}
# }
def publish(cli: Path, registry_dir: Path, data_directory: Path, manifest: dict) -> str:
    request = build_request(Path(data_directory), manifest)
    with tempfile.TemporaryDirectory() as tmp:
        request_path = Path(tmp) / "request.json"
        request_path.write_text(json.dumps(request, ensure_ascii=False), encoding="utf-8")
        completed = subprocess.run(
            [str(Path(cli).resolve()), str(registry_dir), str(data_directory), str(request_path)],
            capture_output=True, text=True, encoding="utf-8",
        )
    if completed.returncode != 0:
        raise PublishError(f"Dataset Registry への公開に失敗しました: {completed.stderr.strip()}")
    return json.loads(completed.stdout)["dataset_id"]
