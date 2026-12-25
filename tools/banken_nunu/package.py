#!/usr/bin/env python3
"""番犬ヌーヌーの個体パッケージ（BankenNunuPackage）を作り、検査し、JSON で保存する。

機械 ID は kadoka.shogi.banken_nunu に固定します。C++ の Model Registry への登録は、
この JSON を入力にして後続で接続します（#202 の分割 8。本モジュールは登録を行いません）。
"""

from __future__ import annotations

import json
from pathlib import Path
from typing import Mapping

# 機械 ID。名前付き AI の名前は変えない。
MACHINE_ID = "kadoka.shogi.banken_nunu"
# パッケージの形式の版。
SCHEMA_VERSION = 1
# パッケージに必須の節。
PACKAGE_SECTIONS: tuple[str, ...] = (
    "metadata",
    "territory",
    "opening_routes",
    "specialist",
    "familiarity",
    "fallback",
    "training_recipe",
    "evaluation",
)


# パッケージの形を検査し、欠けた節と機械 ID の誤りを検出する。
# {
#   "責務": {"validate_package": "BankenNunuPackage の節と機械 ID を検査する"},
#   "処理": ["機械 ID と版を確かめる", "必須の節が揃うか見る"],
#   "引数": {"package": "パッケージの辞書"},
#   "戻り値": {"problems": "見つかった問題の列（空なら正常）"}
# }
def validate_package(package: Mapping[str, object]) -> list[str]:
    problems: list[str] = []
    if package.get("machine_id") != MACHINE_ID:
        problems.append(f"machine_id は {MACHINE_ID} が必要です")
    if package.get("schema_version") != SCHEMA_VERSION:
        problems.append(f"schema_version は {SCHEMA_VERSION} が必要です")
    missing = [section for section in PACKAGE_SECTIONS if section not in package]
    if missing:
        problems.append("欠けた節: " + ", ".join(missing))
    return problems


# 節を集めてパッケージの辞書を作る。
# {
#   "責務": {"build_package": "各節を集め、機械 ID と版を付けたパッケージを作る"},
#   "処理": ["節の辞書に機械 ID と版を加える", "必須の節を検査する", "問題があれば ValueError にする"],
#   "引数": {"sections": "節名から内容への辞書（PACKAGE_SECTIONS の全て）"},
#   "戻り値": {"package": "検査済みのパッケージの辞書"},
#   "エラー": {"ValueError": "必須の節の不足がある時"}
# }
def build_package(sections: Mapping[str, object]) -> dict[str, object]:
    package: dict[str, object] = {
        "machine_id": MACHINE_ID,
        "schema_version": SCHEMA_VERSION,
    }
    package.update(sections)
    problems = validate_package(package)
    if problems:
        raise ValueError("; ".join(problems))
    return package


# パッケージを決定的な JSON 文字列にする（キー順を固定する）。
# {
#   "責務": {"dump_package": "パッケージを安定した JSON 文字列にする"},
#   "引数": {"package": "検査済みのパッケージ"},
#   "戻り値": {"text": "改行で終わる JSON 文字列"}
# }
def dump_package(package: Mapping[str, object]) -> str:
    return json.dumps(package, ensure_ascii=False, sort_keys=True, indent=2) + "\n"


# パッケージを検査してファイルへ書く。
# {
#   "責務": {"write_package": "検査済みのパッケージを UTF-8 の JSON ファイルに書く"},
#   "引数": {"package": "パッケージの辞書", "path": "書き込み先のパス"},
#   "副作用": {"path": "ファイルを作るか上書きする"},
#   "エラー": {"ValueError": "パッケージに問題がある時（書き込みはしない）"}
# }
def write_package(package: Mapping[str, object], path: Path) -> None:
    problems = validate_package(package)
    if problems:
        raise ValueError("; ".join(problems))
    path.write_text(dump_package(package), encoding="utf-8")
