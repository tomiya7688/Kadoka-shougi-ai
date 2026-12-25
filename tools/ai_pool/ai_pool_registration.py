#!/usr/bin/env python3
"""AI Technique Manifest（kadoka.technique_manifest.v1）から AI Pool の登録情報を作る変換と検査（標準ライブラリのみを使う）。

登録情報は Kadoka Best の共通 AI Pool へ1手法1版を登録するための項目を持つ。
対局の組合せ・Rating・学習の実行は扱わない。
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

FORMAT = "kadoka.ai_pool_registration.v1"
# 技術 manifest v1（#209）の列挙値と同じ。#209 の schema が変わった時は同時に更新する。
VALID_GAMES = frozenset({"othello", "shogi", "tetris"})
INFORMATION_TYPES = frozenset({"perfect", "imperfect", "stochastic"})
ROLES = frozenset({"evaluation", "search", "policy", "training_method", "hybrid"})
LAYERS = frozenset({"raw", "integrated", "full", "any"})
TRAINING_COSTS = frozenset({"none", "low", "medium", "high"})
INFERENCE_COSTS = frozenset({"low", "medium", "high"})
DEVICES = frozenset({"cpu", "gpu"})
SIZE_CLASSES = frozenset({"light", "heavy"})
STOCHASTICITY = frozenset({"deterministic", "seeded", "stochastic"})
REVIEW_STATUSES = frozenset({"not_reviewed", "in_review", "reviewed"})
MANIFEST_FORMAT = "kadoka.technique_manifest.v1"
# 変換元の manifest で変換に使う必須項目。#209 の TOP_LEVEL_KEYS の部分集合。
MANIFEST_REQUIRED_KEYS = frozenset(
    {
        "format",
        "technique_id",
        "version",
        "applicable_games",
        "information_type",
        "role",
        "layer",
        "training_required",
        "inference_cost",
        "training_cost",
        "hardware",
        "stochasticity",
        "confidence_support",
        "checkpoint_support",
        "compatible_adapter_capabilities",
        "source",
        "license",
        "cross_game_review",
    }
)
# 登録情報の項目。過不足があれば validate_registration が検出する。
REGISTRATION_KEYS = frozenset(
    {
        "format",
        "entry_id",
        "technique_id",
        "version",
        "games",
        "layer",
        "role",
        "information_type",
        "requires_training",
        "training_cost",
        "inference_cost",
        "stochasticity",
        "confidence_supported",
        "variants",
        "requires_gpu",
        "checkpoint",
        "compatible_capabilities",
        "source_reference",
        "license",
        "review_status",
        "reviewed_games",
    }
)


# {
#   "責務": {"_is_str_list_unique": "値が重複のない文字列の配列かを判定する（空配列は許す）"},
#   "引数": {"value": "検査する値"},
#   "戻り値": "list で、各要素が空でない str かつ重複がなければ True"
# }
def _is_str_list_unique(value: object) -> bool:
    if not isinstance(value, list):
        return False
    if not all(isinstance(item, str) and item.strip() != "" for item in value):
        return False
    return len(set(value)) == len(value)


# {
#   "責務": {"validate_manifest_input": "変換元の技術 manifest が変換に必要な項目を持つかを検査する"},
#   "処理": [
#     "format が技術 manifest v1 であることを確かめる",
#     "変換に使う必須項目の欠落を検出する"
#   ],
#   "引数": {"data": "JSON から読み込んだ技術 manifest の値"},
#   "戻り値": "違反の一覧（『PR0xx 項目: 説明』の文字列）。空なら変換できる"
# }
def validate_manifest_input(data: object) -> list[str]:
    if not isinstance(data, dict):
        return ["PR001 root: ルートはオブジェクトである必要があります"]
    errors: list[str] = []
    if data.get("format") != MANIFEST_FORMAT:
        errors.append(f"PR002 format: {MANIFEST_FORMAT} である必要があります")
    for key in sorted(MANIFEST_REQUIRED_KEYS - set(data)):
        errors.append(f"PR003 {key}: 変換に必要な項目がありません")
    return errors


# {
#   "責務": {"_variants_from_hardware": "技術 manifest の hardware.variants を登録用の variant 一覧へ写す"},
#   "処理": ["各 variant の name、device、size_class を取り出し、順序を保つ"],
#   "引数": {"hardware": "技術 manifest の hardware 項目"},
#   "戻り値": "{name, device, size_class} の list"
# }
def _variants_from_hardware(hardware: dict) -> list[dict]:
    variants = hardware.get("variants", [])
    return [
        {"name": item["name"], "device": item["device"], "size_class": item["size_class"]}
        for item in variants
    ]


# {
#   "責務": {"to_registration": "技術 manifest 1件を AI Pool の登録情報へ変換する"},
#   "処理": [
#     "validate_manifest_input で変換元を検査し、違反があれば ValueError にする",
#     "technique_id と version から entry_id（technique_id@version）を作る",
#     "applicable_games を games、training_required を requires_training、hardware を variants と requires_gpu へ写す",
#     "checkpoint_support、cross_game_review、source、license を登録項目へ写す",
#     "validate_registration で変換結果を検査し、違反があれば ValueError にする"
#   ],
#   "引数": {"manifest": "JSON から読み込んだ技術 manifest の値"},
#   "戻り値": "kadoka.ai_pool_registration.v1 の登録情報の dict"
# }
def to_registration(manifest: dict) -> dict:
    input_errors = validate_manifest_input(manifest)
    if input_errors:
        raise ValueError("; ".join(input_errors))
    hardware = manifest["hardware"]
    review = manifest["cross_game_review"]
    registration = {
        "format": FORMAT,
        "entry_id": f"{manifest['technique_id']}@{manifest['version']}",
        "technique_id": manifest["technique_id"],
        "version": manifest["version"],
        "games": list(manifest["applicable_games"]),
        "layer": manifest["layer"],
        "role": manifest["role"],
        "information_type": manifest["information_type"],
        "requires_training": manifest["training_required"],
        "training_cost": manifest["training_cost"],
        "inference_cost": manifest["inference_cost"],
        "stochasticity": manifest["stochasticity"],
        "confidence_supported": manifest["confidence_support"],
        "variants": _variants_from_hardware(hardware),
        "requires_gpu": bool(hardware.get("gpu_required", False)),
        "checkpoint": {
            "supported": manifest["checkpoint_support"]["supported"],
            "format": manifest["checkpoint_support"]["format"],
        },
        "compatible_capabilities": list(manifest["compatible_adapter_capabilities"]),
        "source_reference": manifest["source"]["reference"],
        "license": manifest["license"],
        "review_status": review["status"],
        "reviewed_games": list(review["reviewed_games"]),
    }
    errors = validate_registration(registration)
    if errors:
        raise ValueError("; ".join(errors))
    return registration


# {
#   "責務": {"_check_enum_value": "登録情報の項目が許可された列挙値かを確かめ、違反を追加する"},
#   "引数": {"data": "登録情報の dict", "key": "検査する項目名", "allowed": "許可された値の集合", "code": "違反コード", "errors": "違反一覧"},
#   "戻り値": "なし（違反があれば errors へ追加する）"
# }
def _check_enum_value(data: dict, key: str, allowed: frozenset, code: str, errors: list[str]) -> None:
    if not isinstance(data.get(key), str) or data.get(key) not in allowed:
        errors.append(f"{code} {key}: 許可された値ではありません")


# {
#   "責務": {"validate_registration": "AI Pool の登録情報を kadoka.ai_pool_registration.v1 の規則で検査する"},
#   "処理": [
#     "未知の項目と欠落項目を検出する",
#     "format と entry_id（technique_id@version と一致）を確かめる",
#     "games、layer、role などの列挙値を確かめる",
#     "requires_training と training_cost の整合、variants の名前の重複と device/size_class を確かめる",
#     "review_status が reviewed の時は reviewed_games が games の範囲で1件以上あることを確かめる"
#   ],
#   "引数": {"data": "登録情報の dict"},
#   "戻り値": "違反の一覧（『PRxxx 項目: 説明』の文字列）。空なら有効"
# }
def validate_registration(data: object) -> list[str]:
    if not isinstance(data, dict):
        return ["PR001 root: ルートはオブジェクトである必要があります"]
    errors: list[str] = []
    for key in sorted(set(data) - REGISTRATION_KEYS):
        errors.append(f"PR004 {key}: 未知の項目です")
    for key in sorted(REGISTRATION_KEYS - set(data)):
        errors.append(f"PR005 {key}: 必須項目がありません")
    if data.get("format") != FORMAT:
        errors.append(f"PR006 format: {FORMAT} である必要があります")

    games = data.get("games")
    if not _is_str_list_unique(games) or not games or not set(games) <= VALID_GAMES:
        errors.append("PR007 games: 1件以上の重複しない game 名（othello、shogi、tetris）が必要です")
        games = []

    technique_id = data.get("technique_id")
    version = data.get("version")
    if data.get("entry_id") != f"{technique_id}@{version}":
        errors.append("PR008 entry_id: technique_id@version と一致する必要があります")

    _check_enum_value(data, "layer", LAYERS, "PR009", errors)
    _check_enum_value(data, "role", ROLES, "PR010", errors)
    _check_enum_value(data, "information_type", INFORMATION_TYPES, "PR011", errors)
    _check_enum_value(data, "training_cost", TRAINING_COSTS, "PR012", errors)
    _check_enum_value(data, "inference_cost", INFERENCE_COSTS, "PR013", errors)
    _check_enum_value(data, "stochasticity", STOCHASTICITY, "PR014", errors)
    _check_enum_value(data, "review_status", REVIEW_STATUSES, "PR015", errors)

    requires_training = data.get("requires_training")
    training_cost = data.get("training_cost")
    if isinstance(requires_training, bool) and training_cost in TRAINING_COSTS:
        if requires_training and training_cost == "none":
            errors.append("PR016 training_cost: 学習が必要な手法は none にできません")
        if not requires_training and training_cost != "none":
            errors.append("PR016 training_cost: 学習が不要な手法は none である必要があります")
    if not isinstance(requires_training, bool):
        errors.append("PR017 requires_training: bool である必要があります")

    variants = data.get("variants")
    if not isinstance(variants, list):
        errors.append("PR018 variants: list である必要があります")
    else:
        names = [item.get("name") for item in variants if isinstance(item, dict)]
        if len(names) != len(variants) or len(set(names)) != len(names):
            errors.append("PR018 variants: 各 variant は重複しない name を持つ必要があります")
        for item in variants:
            if not isinstance(item, dict) or item.get("device") not in DEVICES or item.get("size_class") not in SIZE_CLASSES:
                errors.append("PR019 variants: device は cpu/gpu、size_class は light/heavy である必要があります")
                break

    for key in ("confidence_supported", "requires_gpu"):
        if not isinstance(data.get(key), bool):
            errors.append(f"PR020 {key}: bool である必要があります")

    reviewed_games = data.get("reviewed_games")
    if not _is_str_list_unique(reviewed_games) or not set(reviewed_games) <= set(games):
        errors.append("PR021 reviewed_games: games の範囲で重複しない game 名の配列である必要があります")
    elif data.get("review_status") == "reviewed" and not reviewed_games:
        errors.append("PR021 reviewed_games: reviewed の時は1件以上の game が必要です")

    return errors


# {
#   "責務": {"main": "技術 manifest を登録情報へ変換し、JSON で表示する CLI"},
#   "処理": [
#     "引数の各 manifest を読み、to_registration で変換する",
#     "1件でも違反があれば、違反を標準エラーへ出して終了コード 1 を返す",
#     "成功時は登録情報の JSON 配列を標準出力へ書く"
#   ],
#   "引数": {"paths": "変換する技術 manifest のパス（コマンドライン）"},
#   "戻り値": "正常なら 0、違反があれば 1"
# }
def main() -> int:
    parser = argparse.ArgumentParser(description="技術 manifest を AI Pool の登録情報へ変換する")
    parser.add_argument("paths", nargs="+", type=Path)
    args = parser.parse_args()

    registrations: list[dict] = []
    failed = False
    for path in args.paths:
        try:
            manifest = json.loads(path.read_text(encoding="utf-8"))
            registrations.append(to_registration(manifest))
        except (OSError, json.JSONDecodeError, ValueError, KeyError, TypeError) as exc:
            print(f"{path}: {exc}", file=sys.stderr)
            failed = True
    if failed:
        return 1
    print(json.dumps(registrations, ensure_ascii=False, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
