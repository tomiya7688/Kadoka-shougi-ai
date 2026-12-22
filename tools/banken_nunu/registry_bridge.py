#!/usr/bin/env python3
"""番犬ヌーヌーの登録の Python 側（標準ライブラリのみ、#202 の分割 4・8）。

`kadoka_banken_nunu_bridge` の dataset-add と model-add を呼び、登録の 1 行（タブ区切り 13 項目）を渡します。
登録の結果は「added」か「exists」だけを受け付けます。項目の順は C++ の DatasetMetadata・ModelManifest と同じです。
"""

from __future__ import annotations

import subprocess
from collections.abc import Mapping, Sequence

# Dataset の登録の項目（DatasetMetadata のフィールド順）。
DATASET_FIELDS = (
    "dataset_id",
    "source_type",
    "generator_model_id",
    "generator_model_version",
    "opponent_model_id",
    "opponent_model_version",
    "parent_dataset_id",
    "generation",
    "search_config_hash",
    "training_config_hash",
    "created_at",
    "license",
    "role",
)
# Model の登録の項目（ModelManifest のフィールド順）。
MODEL_FIELDS = (
    "model_id",
    "model_version",
    "model_type",
    "artifact_format",
    "artifact_format_version",
    "api_version",
    "artifact_sha256",
    "source_kind",
    "source_reference",
    "license",
    "runtime_id",
    "min_memory_mb",
    "min_threads",
)
# 登録の結果として認める値。
REGISTRY_RESULTS = ("added", "exists")
# bridge 1 回の呼び出しの待ち時間（秒）。仮の値: #202（実測後に定義）。
REGISTRY_TIMEOUT_SECONDS = 30.0
_FORBIDDEN_CHARS = ("\t", "\n", "\r")


# 登録の失敗（終了コード・出力の不一致）を表す例外。
# {
#   "責務": {"RegistryBridgeError": "登録 bridge の失敗（終了コード 1・想定外の結果）を呼び出し側へ伝える"},
#   "補足": ["標準の RuntimeError を継承する"]
# }
class RegistryBridgeError(RuntimeError):
    pass


# 登録の 1 行を作る。項目の集合と順を検査し、タブ区切りにする。
# {
#   "責務": {"metadata_to_row": "辞書の値を、指定された項目の順のタブ区切りの 1 行にする"},
#   "処理": ["辞書のキーが項目の集合と完全に一致するか検査する", "値を文字列にし、タブ・改行を含まないか検査する", "項目の順に TAB で連結する"],
#   "引数": {"fields": "項目名の列（DATASET_FIELDS または MODEL_FIELDS）", "values": "項目名から値への辞書"},
#   "戻り値": {"row": "タブ区切りの 1 行（改行は含まない）"},
#   "副作用": ["なし"],
#   "エラー": {"ValueError": "キーの過不足・禁止文字・空の項目の時"}
# }
def metadata_to_row(fields: Sequence[str], values: Mapping[str, object]) -> str:
    if set(values.keys()) != set(fields):
        raise ValueError("登録の項目が必要な項目と一致しません")
    cells: list[str] = []
    for name in fields:
        text = str(values[name])
        if any(char in text for char in _FORBIDDEN_CHARS):
            raise ValueError(f"{name} にタブや改行は含められません")
        cells.append(text)
    return "\t".join(cells)


# bridge の登録動作（dataset-add・model-add）を 1 回呼び、結果を返す。
# {
#   "責務": {"run_registry_add": "登録 bridge を 1 回呼び、added か exists の結果を返す"},
#   "処理": ["コマンドに動作名と保存先を付けて起動する", "行を標準入力に渡す", "終了コードが 0 で結果が既知の値なら返す"],
#   "引数": {
#     "command": "bridge の実行コマンドの列（例: [\"build/kadoka_banken_nunu_bridge\"]）",
#     "verb": "dataset-add か model-add", "registry_dir": "保存先のディレクトリ", "row": "タブ区切りの 1 行"
#   },
#   "戻り値": {"result": "added か exists"},
#   "副作用": ["保存先へ登録の書込みを行う（bridge が行う）"],
#   "エラー": {"RegistryBridgeError": "終了コードが 0 以外、タイムアウト、想定外の結果の時", "ValueError": "動作名が未知の時"}
# }
def run_registry_add(command: Sequence[str], verb: str, registry_dir: str, row: str) -> str:
    if verb not in ("dataset-add", "model-add"):
        raise ValueError("動作名は dataset-add か model-add が必要です")
    try:
        completed = subprocess.run(
            [*command, verb, registry_dir],
            input=row + "\n",
            capture_output=True,
            text=True,
            timeout=REGISTRY_TIMEOUT_SECONDS,
            check=False,
        )
    except subprocess.TimeoutExpired as error:
        raise RegistryBridgeError("登録 bridge が時間内に終わりませんでした") from error
    if completed.returncode != 0:
        raise RegistryBridgeError(f"登録 bridge が失敗しました: {completed.stderr.strip()}")
    result = completed.stdout.strip()
    if result not in REGISTRY_RESULTS:
        raise RegistryBridgeError("登録 bridge の結果が想定外です")
    return result


# Model の登録の値（MODEL_FIELDS のキーの辞書）を model-add に渡して登録する。
# {
#   "責務": {"register_model": "Model の値を 13 項目の行にして model-add を呼び、結果（added か exists）を返す"},
#   "処理": ["metadata_to_row で MODEL_FIELDS の順の行にする", "run_registry_add で model-add を呼ぶ"],
#   "引数": {"command": "kadoka_banken_nunu_bridge の実行ファイルのコマンド", "registry_dir": "Model registry の保存先", "values": "MODEL_FIELDS のキーを持つ辞書"},
#   "戻り値": {"result": "「added」または「exists」"},
#   "エラー": {"ValueError": "項目の欠け・タブや改行を含む時", "RegistryBridgeError": "bridge の失敗・想定外の結果の時"}
# }
def register_model(command: Sequence[str], registry_dir: str, values: Mapping[str, object]) -> str:
    row = metadata_to_row(MODEL_FIELDS, values)
    return run_registry_add(command, "model-add", registry_dir, row)
