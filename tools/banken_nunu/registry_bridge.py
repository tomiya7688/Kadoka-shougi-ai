#!/usr/bin/env python3
"""番犬ヌーヌーの未接続部分を、C++ の既存部品へ接続する Python 側の口（#202 の分割 2・4・8）。

- 定跡候補: C++ の OpeningProvider（InMemoryOpeningProvider）を kadoka_banken_nunu_bridge 経由で呼ぶ。
- Dataset: territory_recipe のマニフェストを C++ の Dataset Registry へ登録する。
- Model: BankenNunuPackage を C++ の Model Registry へ登録する。

実行ファイルは CMake の kadoka_banken_nunu_bridge です。標準ライブラリのみを使います。
"""

from __future__ import annotations

import hashlib
import subprocess
from pathlib import Path
from typing import Callable, Mapping, Sequence

from banken_nunu_territory import config_hash
from package import MACHINE_ID, SCHEMA_VERSION
from shogi_adapter import sfen_position_id

# C++ の行形式の終端の行。
END_MARK = "END"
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


# 定跡候補を C++ の OpeningProvider に問い合わせるための常駐プロセス。
# {
#   "責務": {"OpeningBridge": "kadoka_banken_nunu_bridge opening を起動し、局面識別子ごとの候補を返す"},
#   "フィールド": {"_proc": "常駐プロセス", "_book": "定跡ファイルのパス"},
#   "副作用": ["子プロセスを起動する", "close で終了させる"],
#   "エラー": {"RuntimeError": "子プロセスが応答しない・終了した時"}
# }
class OpeningBridge:
    # {
    #   "責務": {"__init__": "定跡ファイルを指定して実行ファイルを起動する"},
    #   "引数": {"binary": "kadoka_banken_nunu_bridge の実行ファイル", "book": "定跡の行（position_key TAB sfen TAB usi TAB confidence TAB weight）のファイル"},
    #   "副作用": ["子プロセスを起動する"]
    # }
    def __init__(self, binary: Path, book: Path) -> None:
        self._book = book
        self._proc = subprocess.Popen(
            [str(binary), "opening", str(book)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )

    # {
    #   "責務": {"candidates": "局面識別子の定跡候補を（USI, 信頼度, 重み）の列で返す"},
    #   "処理": ["識別子を 1 行送る", "END まで読む", "候補の行を分ける"],
    #   "引数": {"position_key": "局面の識別子（空でないこと）"},
    #   "戻り値": {"candidates": "候補の列。未登録なら空"},
    #   "エラー": {"RuntimeError": "子プロセスが応答しない・終了した時"}
    # }
    def candidates(self, position_key: str) -> list[tuple[str, float, float]]:
        if not position_key or "\n" in position_key or "\t" in position_key:
            raise ValueError("局面の識別子は空でない 1 行にしてください")
        if self._proc.stdin is None or self._proc.stdout is None or self._proc.poll() is not None:
            raise RuntimeError("kadoka_banken_nunu_bridge が起動していません")
        self._proc.stdin.write(position_key + "\n")
        self._proc.stdin.flush()
        result: list[tuple[str, float, float]] = []
        while True:
            line = self._proc.stdout.readline()
            if line == "":
                raise RuntimeError("kadoka_banken_nunu_bridge が応答を終えました")
            line = line.rstrip("\n")
            if line == END_MARK:
                return result
            usi, confidence, weight = line.split("\t")
            result.append((usi, float(confidence), float(weight)))

    # {
    #   "責務": {"close": "子プロセスを終了させる"},
    #   "副作用": ["標準入力を閉じ、プロセスを待つ"],
    #   "エラー": {"RuntimeError": "終了コードが 0 以外の時（標準エラーを含む）"}
    # }
    def close(self) -> None:
        if self._proc.stdin is not None:
            self._proc.stdin.close()
        _, stderr = self._proc.communicate(timeout=30)
        if self._proc.returncode != 0:
            raise RuntimeError(f"kadoka_banken_nunu_bridge が失敗で終了しました: {stderr.strip()}")

    # {
    #   "責務": {"__enter__": "with 文の開始で自分を返す"},
    #   "戻り値": {"bridge": "自分"}
    # }
    def __enter__(self) -> "OpeningBridge":
        return self

    # {
    #   "責務": {"__exit__": "with 文の終了で子プロセスを閉じる"},
    #   "引数": {"exc": "例外情報（使わない）"}
    # }
    def __exit__(self, *exc: object) -> None:
        self.close()


# OpeningBridge を、コアの OpeningProviderSource が使う「SFEN から USI 候補」の関数にする。
# {
#   "責務": {"opening_provider_from_bridge": "C++ の OpeningProvider を OpeningProviderSource の provider 引数の形にする"},
#   "処理": ["SFEN から手数を除いた局面識別子を作る", "定跡候補を問い合わせる", "信頼度と重みの高い順に USI を並べる"],
#   "引数": {"bridge": "起動済みの OpeningBridge"},
#   "戻り値": {"provider": "SFEN を受け取り USI 候補の列を返す関数"},
#   "補足": ["並べ替えは信頼度、次に重みの降順。同点は USI の昇順（決定的）"]
# }
def opening_provider_from_bridge(bridge: OpeningBridge) -> Callable[[str], Sequence[str]]:
    def provider(sfen: str) -> Sequence[str]:
        found = bridge.candidates(sfen_position_id(sfen))
        ordered = sorted(found, key=lambda item: (-item[1], -item[2], item[0]))
        return [usi for usi, _, _ in ordered]

    return provider


# 1 行の形式（タブ区切り）に変換して、実行ファイルへ登録させる。
# {
#   "責務": {"_run_add": "kadoka_banken_nunu_bridge の dataset-add または model-add を 1 回実行し、結果を返す"},
#   "処理": ["値を項目の順に並べてタブで連結する", "標準入力へ渡して実行する", "added または exists を返す"],
#   "引数": {"binary": "実行ファイル", "command": "dataset-add または model-add", "registry_dir": "registry の保存先", "values": "項目の順の値"},
#   "戻り値": {"added": "新規に登録した場合 True（既存の同一内容なら False）"},
#   "エラー": {"RuntimeError": "C++ 側が拒否した時（標準エラーの内容を含む）"}
# }
def _run_add(binary: Path, command: str, registry_dir: Path, values: Sequence[str]) -> bool:
    for value in values:
        if "\t" in value or "\n" in value:
            raise ValueError("登録の値にタブや改行を含めません")
    line = "\t".join(values) + "\n"
    completed = subprocess.run(
        [str(binary), command, str(registry_dir)],
        input=line,
        capture_output=True,
        text=True,
        encoding="utf-8",
        check=False,
    )
    if completed.returncode != 0:
        raise RuntimeError(f"{command} が失敗しました: {completed.stderr.strip()}")
    status = completed.stdout.strip()
    if status not in ("added", "exists"):
        raise RuntimeError(f"{command} の応答が想定外です: {status}")
    return status == "added"


# territory_recipe のマニフェストを、Dataset Registry の 13 項目の行にする。
# {
#   "責務": {"dataset_values_from_recipe": "Recipe のマニフェストを Dataset の項目の順の値にする"},
#   "処理": [
#     "外部データを含むなら source_type を external、無ければ self_play にする（リーグ対局は自己生成として扱う）",
#     "dataset_id を recipe の設定 hash の先頭 16 桁から作る",
#     "search と training の設定 hash に、マニフェストの設定 hash を入れる（Recipe は両方を分けて持たないため。仮の値: #202）",
#     "生成元・対戦相手は空（Recipe は単一の生成器を持たないため）"
#   ],
#   "引数": {
#     "recipe": "territory_recipe.build_recipe_manifest の辞書",
#     "created_at": "UTC の作成日時（YYYY-MM-DDTHH:MM:SSZ）",
#     "license": "利用条件（空不可）"
#   },
#   "戻り値": {"values": "DATASET_FIELDS の順の値の列"},
#   "補足": ["仮の値は無い。dataset_id の桁数 16 は #202 の provenance 方針に合わせた表示用の長さ（仮の値: #202）"]
# }
def dataset_values_from_recipe(recipe: Mapping[str, object], created_at: str, license_text: str) -> list[str]:
    sources = recipe.get("sources")
    if not isinstance(sources, Mapping):
        raise ValueError("recipe に sources がありません")
    source_type = "external" if int(sources.get("external", 0)) > 0 else "self_play"  # type: ignore[arg-type]
    digest = config_hash(dict(recipe))
    dataset_id = "banken-nunu-recipe-" + digest[:16]  # 仮の値: #202（表示用の桁数）
    return [
        dataset_id,
        source_type,
        "",
        "",
        "",
        "",
        "",
        "0",
        digest,
        digest,
        created_at,
        license_text,
        "training",
    ]


# BankenNunuPackage の JSON を、Model Registry の 13 項目の行にする。
# {
#   "責務": {"model_values_from_package": "パッケージの JSON とファイルの SHA-256 を Model の項目の順の値にする"},
#   "処理": ["機械 ID を model_id にする", "パッケージの形式版を artifact_format_version にする", "ファイルの SHA-256 を計算する"],
#   "引数": {
#     "artifact": "書き出し済みのパッケージ JSON のパス",
#     "model_version": "モデル版（空不可）",
#     "source_reference": "出典の識別子",
#     "license": "利用条件",
#     "runtime_id": "必須の runtime 識別子",
#     "min_memory_mb": "必須メモリ（MiB）",
#     "min_threads": "必須スレッド数"
#   },
#   "戻り値": {"values": "MODEL_FIELDS の順の値の列"},
#   "補足": ["source_kind は user_trained（番犬ヌーヌーは自作の個体）", "api_version は 1（仮の値: #202）"]
# }
def model_values_from_package(
    artifact: Path,
    model_version: str,
    source_reference: str,
    license_text: str,
    runtime_id: str,
    min_memory_mb: int,
    min_threads: int,
) -> list[str]:
    digest = hashlib.sha256(artifact.read_bytes()).hexdigest()
    return [
        MACHINE_ID,
        model_version,
        "banken_nunu_package",
        "json_package",
        str(SCHEMA_VERSION),
        "1",  # 仮の値: #202（実行 API の版）
        digest,
        "user_trained",
        source_reference,
        license_text,
        runtime_id,
        str(min_memory_mb),
        str(min_threads),
    ]


# Dataset Registry へ Recipe を登録する（分割 4 の接続点）。
# {
#   "責務": {"register_recipe": "territory_recipe のマニフェストを C++ の Dataset Registry へ登録する"},
#   "処理": ["項目を作る", "kadoka_banken_nunu_bridge dataset-add で登録する"],
#   "引数": {"binary": "実行ファイル", "registry_dir": "Dataset Registry の保存先", "recipe": "マニフェスト", "created_at": "UTC 日時", "license": "利用条件"},
#   "戻り値": {"added": "新規登録なら True"},
#   "エラー": {"RuntimeError": "C++ 側が拒否した時"},
#   "副作用": {"registry_dir": "レコードを 1 件書く"}
# }
def register_recipe(binary: Path, registry_dir: Path, recipe: Mapping[str, object], created_at: str, license_text: str) -> bool:
    values = dataset_values_from_recipe(recipe, created_at, license_text)
    return _run_add(binary, "dataset-add", registry_dir, values)


# Model Registry へ BankenNunuPackage を登録する（分割 8 の接続点）。
# {
#   "責務": {"register_package": "書き出し済みのパッケージを C++ の Model Registry へ登録する"},
#   "処理": ["項目を作る", "kadoka_banken_nunu_bridge model-add で登録する"],
#   "引数": {"binary": "実行ファイル", "registry_dir": "Model Registry の保存先", "artifact": "パッケージ JSON のパス", "model_version": "モデル版", "source_reference": "出典", "license": "利用条件", "runtime_id": "runtime", "min_memory_mb": "メモリ（MiB）", "min_threads": "スレッド数"},
#   "戻り値": {"added": "新規登録なら True（同内容の再登録は False）"},
#   "エラー": {"RuntimeError": "同じ版で内容が違う等、C++ 側が拒否した時"},
#   "副作用": {"registry_dir": "マニフェストを 1 件書く"}
# }
def register_package(
    binary: Path,
    registry_dir: Path,
    artifact: Path,
    model_version: str,
    source_reference: str,
    license_text: str,
    runtime_id: str,
    min_memory_mb: int,
    min_threads: int,
) -> bool:
    values = model_values_from_package(artifact, model_version, source_reference, license_text, runtime_id, min_memory_mb, min_threads)
    return _run_add(binary, "model-add", registry_dir, values)
