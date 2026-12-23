#!/usr/bin/env python3
"""AI Technique Manifest v1 を検証し、AI Pool 登録用の要約へ変換する。

手法（Technique）の定義だけを扱い、具体的な checkpoint は含めない。
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

SCHEMA_PATH = Path(__file__).with_name("technique_manifest_v1.schema.json")
SCHEMA_NAME = "kadoka.ai_technique_manifest"
SCHEMA_VERSION = 1


# {
#   責務: [load_schema: 検証規則を定めたスキーマ JSON を読み、名前と版を確かめる]
#   処理: [JSON を読み、schema 名と schema_version が v1 の値であることを確かめる]
#   引数: [path: スキーマ JSON のパス]
#   戻り値: [schema: 必須項目・許可値・パターンを持つ辞書]
#   エラー: [ValueError: schema 名または版が想定と違う時]
#   補足: [検証規則の正本はこの JSON にある。コードは構造と相互関係だけを持つ]
# }
def load_schema(path: Path = SCHEMA_PATH) -> dict[str, Any]:
    schema = json.loads(path.read_text(encoding="utf-8"))
    if schema.get("schema") != SCHEMA_NAME or schema.get("schema_version") != SCHEMA_VERSION:
        raise ValueError(f"{path}: スキーマ名または版が v1 ではありません")
    return schema


# {
#   責務: [_err: 問題を場所・コード・理由つきの1行として追加する]
#   処理: [errors に「場所: コード 理由」の文字列を追加する]
#   引数: [errors: 問題の一覧, path: 問題の場所, code: 問題の種類, message: 理由]
#   戻り値: [なし]
#   副作用: [errors を変更する]
# }
def _err(errors: list[str], path: str, code: str, message: str) -> None:
    errors.append(f"{path}: {code} {message}")


# {
#   責務: [_check_string: 空でない文字列であり、必要ならパターンに合うかを確かめる]
#   処理: [文字列・空でないこと・正規表現の全体一致を順に確かめる]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値, pattern: 任意の正規表現]
#   戻り値: [bool: 問題が無ければ True]
#   副作用: [問題があれば errors に追加する]
# }
def _check_string(errors: list[str], path: str, value: Any, pattern: str | None = None) -> bool:
    if not isinstance(value, str) or not value.strip():
        _err(errors, path, "TM010", "空でない文字列である必要があります")
        return False
    if pattern is not None and not re.fullmatch(pattern, value):
        _err(errors, path, "TM011", f"パターン {pattern} に合いません")
        return False
    return True


# {
#   責務: [_check_bool: 真偽値であるかを確かめる]
#   処理: [bool 型かを確かめる（整数の 0/1 は拒否する）]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値]
#   戻り値: [bool: 問題が無ければ True]
#   副作用: [問題があれば errors に追加する]
# }
def _check_bool(errors: list[str], path: str, value: Any) -> bool:
    if not isinstance(value, bool):
        _err(errors, path, "TM013", "真偽値である必要があります")
        return False
    return True


# {
#   責務: [_check_enum: 値が許可された列挙の1つかを確かめる]
#   処理: [文字列で、allowed に含まれるかを確かめる]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値, allowed: 許可値の列]
#   戻り値: [bool: 問題が無ければ True]
#   副作用: [問題があれば errors に追加する]
# }
def _check_enum(errors: list[str], path: str, value: Any, allowed: list[str]) -> bool:
    if not isinstance(value, str) or value not in allowed:
        _err(errors, path, "TM012", f"次のいずれかである必要があります: {', '.join(allowed)}")
        return False
    return True


# {
#   責務: [_check_enum_list: 許可値の列の重複なし配列かを確かめる]
#   処理: [配列・要素数の下限・各要素の許可値・重複の無さを順に確かめる]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値, allowed: 許可値の列, min_items: 要素数の下限]
#   戻り値: [bool: 問題が無ければ True]
#   副作用: [問題があれば errors に追加する]
# }
def _check_enum_list(
    errors: list[str], path: str, value: Any, allowed: list[str], min_items: int = 1
) -> bool:
    if not isinstance(value, list) or len(value) < min_items:
        _err(errors, path, "TM014", f"{min_items} 件以上の配列である必要があります")
        return False
    ok = True
    for index, item in enumerate(value):
        ok = _check_enum(errors, f"{path}[{index}]", item, allowed) and ok
    if len(set(map(str, value))) != len(value):
        _err(errors, path, "TM015", "重複する値は使えません")
        ok = False
    return ok


# {
#   責務: [_check_string_list: 空でない文字列の配列かを確かめる]
#   処理: [配列・要素数の下限・各要素の文字列・パターン・重複の無さを順に確かめる]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値, pattern: 要素の正規表現, min_items: 要素数の下限]
#   戻り値: [bool: 問題が無ければ True]
#   副作用: [問題があれば errors に追加する]
# }
def _check_string_list(
    errors: list[str], path: str, value: Any, pattern: str | None = None, min_items: int = 1
) -> bool:
    if not isinstance(value, list) or len(value) < min_items:
        _err(errors, path, "TM014", f"{min_items} 件以上の配列である必要があります")
        return False
    ok = True
    for index, item in enumerate(value):
        ok = _check_string(errors, f"{path}[{index}]", item, pattern) and ok
    if len(set(map(str, value))) != len(value):
        _err(errors, path, "TM015", "重複する値は使えません")
        ok = False
    return ok


# {
#   責務: [_check_object: 辞書であり、項目名が必須と任意の範囲に収まるかを確かめる]
#   処理: [辞書かを確かめ、不足する必須項目と余分な項目を報告する]
#   引数: [errors: 問題の一覧, path: 場所, value: 検査する値, required: 必須項目, optional: 任意項目]
#   戻り値: [bool: 辞書で必須項目が揃っていれば True（余分な項目があっても内部の検査は続けられる）]
#   副作用: [問題があれば errors に追加する]
# }
def _check_object(
    errors: list[str],
    path: str,
    value: Any,
    required: tuple[str, ...],
    optional: tuple[str, ...] = (),
) -> bool:
    if not isinstance(value, dict):
        _err(errors, path, "TM004", "オブジェクトである必要があります")
        return False
    present = True
    for key in required:
        if key not in value:
            _err(errors, f"{path}.{key}", "TM002", "必須項目がありません")
            present = False
    for key in sorted(set(value) - set(required) - set(optional)):
        _err(errors, f"{path}.{key}", "TM003", "未知の項目です")
    return present


# {
#   責務: [_check_variants: 実行形態（CPU/GPU・light/heavy）の一覧を検査する]
#   処理: [variant_id の形式、device と weight の許可値、ID の重複、CPU 版の有無を確かめる]
#   引数: [errors: 問題の一覧, value: variants の値, schema: 検証規則]
#   戻り値: [なし]
#   副作用: [問題があれば errors に追加する]
#   補足: [CPU 版を1つ以上要求する。GPU が使えない時のフォールバックを残すため（#209 の CPU/GPU 区別）]
# }
def _check_variants(errors: list[str], value: Any, schema: dict[str, Any]) -> None:
    path = "$.variants"
    if not isinstance(value, list) or not value:
        _err(errors, path, "TM014", "1件以上の配列である必要があります")
        return
    ids: list[str] = []
    has_cpu = False
    for index, variant in enumerate(value):
        item_path = f"{path}[{index}]"
        if not _check_object(errors, item_path, variant, ("variant_id", "device", "weight")):
            continue
        if _check_string(errors, f"{item_path}.variant_id", variant["variant_id"], schema["variant_id_pattern"]):
            ids.append(variant["variant_id"])
        _check_enum(errors, f"{item_path}.device", variant["device"], schema["enums"]["device"])
        _check_enum(errors, f"{item_path}.weight", variant["weight"], schema["enums"]["weight"])
        has_cpu = has_cpu or variant["device"] == "cpu"
    if len(set(ids)) != len(ids):
        _err(errors, path, "TM015", "variant_id は重複できません")
    if not has_cpu:
        _err(errors, path, "TM025", "CPU で動く variant を1つ以上含めてください（GPU が使えない時のフォールバック）")


# {
#   責務: [_check_contracts: 入力と出力の契約を検査する]
#   処理: [input_contract と output_contract の項目と値を確かめる]
#   引数: [errors: 問題の一覧, data: manifest の辞書, schema: 検証規則]
#   戻り値: [なし]
#   副作用: [問題があれば errors に追加する]
# }
def _check_contracts(errors: list[str], data: dict[str, Any], schema: dict[str, Any]) -> None:
    input_contract = data.get("input_contract")
    if _check_object(errors, "$.input_contract", input_contract, ("observation", "format")):
        _check_string(errors, "$.input_contract.observation", input_contract["observation"])
        _check_string(errors, "$.input_contract.format", input_contract["format"])
    output_contract = data.get("output_contract")
    if _check_object(errors, "$.output_contract", output_contract, ("kind", "format")):
        _check_enum(errors, "$.output_contract.kind", output_contract["kind"], schema["enums"]["output_kind"])
        _check_string(errors, "$.output_contract.format", output_contract["format"])


# {
#   責務: [_check_source_and_review: 出典・根拠・横断レビューの項目を検査する]
#   処理: [source、experiment_evidence、cross_game_review を確かめ、承認時は全対象ゲームを確認済みとする]
#   引数: [errors: 問題の一覧, data: manifest の辞書, schema: 検証規則]
#   戻り値: [なし]
#   副作用: [問題があれば errors に追加する]
#   補足: [ライセンスと出典は必須。承認は applicable_games の全件が reviewed_games に入る時だけ許す]
# }
def _check_source_and_review(errors: list[str], data: dict[str, Any], schema: dict[str, Any]) -> None:
    source = data.get("source")
    if _check_object(errors, "$.source", source, ("project", "origin_doc", "license"), ("upstream_url",)):
        for key in ("project", "origin_doc", "license"):
            _check_string(errors, f"$.source.{key}", source[key])
        if "upstream_url" in source:
            _check_string(errors, "$.source.upstream_url", source["upstream_url"])

    evidence = data.get("experiment_evidence")
    if not isinstance(evidence, list):
        _err(errors, "$.experiment_evidence", "TM004", "配列である必要があります")
    else:
        for index, item in enumerate(evidence):
            path = f"$.experiment_evidence[{index}]"
            if _check_object(errors, path, item, ("evidence_id", "summary", "result_ref")):
                for key in ("evidence_id", "summary", "result_ref"):
                    _check_string(errors, f"{path}.{key}", item[key])

    review = data.get("cross_game_review")
    if _check_object(errors, "$.cross_game_review", review, ("status", "reviewed_games")):
        _check_enum(errors, "$.cross_game_review.status", review["status"], schema["enums"]["review_status"])
        reviewed_ok = _check_enum_list(
            errors, "$.cross_game_review.reviewed_games", review["reviewed_games"], schema["games"], min_items=0
        )
        applicable_value = data.get("applicable_games")
        if reviewed_ok and isinstance(applicable_value, list):
            applicable = set(applicable_value)
            reviewed = set(review["reviewed_games"])
            if not reviewed <= applicable:
                _err(errors, "$.cross_game_review.reviewed_games", "TM022", "applicable_games に無いゲームは含められません")
            if review["status"] == "approved" and reviewed != applicable:
                _err(errors, "$.cross_game_review.status", "TM023", "approved には全対象ゲームのレビューが必要です")


# {
#   責務: [validate_manifest: manifest の全項目を検査し、問題の一覧を返す]
#   処理: [必須・未知の項目、各値の型と許可値、学習と checkpoint と費用の整合、契約、出典、横断レビューの順に確かめる]
#   引数: [data: 読み込んだ manifest の値, schema: load_schema の戻り値]
#   戻り値: [errors: 問題の一覧（場所・コード・理由）。空なら有効]
#   副作用: [なし]
#   補足: [1件でも問題があれば無効。checkpoint の実体は含めない（手法と checkpoint の分離）]
# }
def validate_manifest(data: Any, schema: dict[str, Any]) -> list[str]:
    errors: list[str] = []
    if not isinstance(data, dict):
        return ["$: TM001 ルートはオブジェクトである必要があります"]

    required = set(schema["required_keys"])
    for key in sorted(required - set(data)):
        _err(errors, f"$.{key}", "TM002", "必須項目がありません")
    for key in sorted(set(data) - required):
        _err(errors, f"$.{key}", "TM003", "未知の項目です")

    if data.get("schema") != SCHEMA_NAME:
        _err(errors, "$.schema", "TM004", f"{SCHEMA_NAME} である必要があります")
    version = data.get("schema_version")
    if not isinstance(version, int) or isinstance(version, bool) or version != SCHEMA_VERSION:
        _err(errors, "$.schema_version", "TM005", f"{SCHEMA_VERSION} のみ受け付けます")

    _check_string(errors, "$.technique_id", data.get("technique_id"), schema["technique_id_pattern"])
    for key in ("version", "name", "summary"):
        _check_string(errors, f"$.{key}", data.get(key))

    enums = schema["enums"]
    _check_enum_list(errors, "$.applicable_games", data.get("applicable_games"), schema["games"])
    _check_enum(errors, "$.information_type", data.get("information_type"), enums["information_type"])
    _check_enum(errors, "$.role", data.get("role"), enums["role"])
    _check_enum(errors, "$.layer", data.get("layer"), enums["layer"])

    training = data.get("training_required")
    training_ok = _check_bool(errors, "$.training_required", training)
    training_cost_ok = _check_enum(errors, "$.training_cost", data.get("training_cost"), enums["training_cost"])
    if training_ok and training_cost_ok:
        if not training and data["training_cost"] != "none":
            _err(errors, "$.training_cost", "TM020", "training_required が false の時は none にします")
        if training and data["training_cost"] == "none":
            _err(errors, "$.training_cost", "TM020", "training_required が true の時は none にできません")
    _check_enum(errors, "$.inference_cost", data.get("inference_cost"), enums["inference_cost"])
    _check_enum(errors, "$.stochasticity", data.get("stochasticity"), enums["stochasticity"])
    _check_bool(errors, "$.confidence_support", data.get("confidence_support"))
    checkpoint_ok = _check_bool(errors, "$.checkpoint_support", data.get("checkpoint_support"))
    if training is True and checkpoint_ok and data["checkpoint_support"] is False:
        _err(errors, "$.checkpoint_support", "TM021", "学習が必要な手法は checkpoint に対応する必要があります")

    _check_variants(errors, data.get("variants"), schema)
    _check_contracts(errors, data, schema)
    _check_string_list(errors, "$.strengths", data.get("strengths"))
    _check_string_list(errors, "$.failure_modes", data.get("failure_modes"))
    _check_source_and_review(errors, data, schema)
    _check_string_list(errors, "$.adapter_capabilities", data.get("adapter_capabilities"), schema["adapter_capability_pattern"])
    return errors


# {
#   責務: [validate_file: JSON ファイルを読み、manifest として検査する]
#   処理: [ファイルを UTF-8 の JSON として読み、validate_manifest に渡す]
#   引数: [path: manifest のパス, schema: load_schema の戻り値]
#   戻り値: [errors: 問題の一覧。読めない・JSON でない時は TM000]
#   副作用: [ファイルを読む]
# }
def validate_file(path: Path, schema: dict[str, Any]) -> list[str]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return [f"{path}: TM000 {exc}"]
    return [f"{path}: {message}" for message in validate_manifest(data, schema)]


# {
#   責務: [to_ai_pool_entry: 有効な manifest を AI Pool 登録用の要約へ変換する]
#   処理: [validate_manifest で検証し、登録に必要な項目だけを取り出す。ゲームは schema の順に並べる]
#   引数: [data: manifest の辞書, schema: load_schema の戻り値]
#   戻り値: [entry: technique_id・version・対象ゲーム・variant・機能・ライセンスなどを持つ辞書]
#   エラー: [ValueError: manifest が無効な時（問題の一覧を含む）]
#   副作用: [なし]
#   補足: [checkpoint の実体は含めない。AI Pool の正式な形式は #4 の決定に従う]
# }
def to_ai_pool_entry(data: Any, schema: dict[str, Any]) -> dict[str, Any]:
    errors = validate_manifest(data, schema)
    if errors:
        raise ValueError("\n".join(errors))
    games = set(data["applicable_games"])
    return {
        "technique_id": data["technique_id"],
        "version": data["version"],
        "name": data["name"],
        "applicable_games": [game for game in schema["games"] if game in games],
        "variants": [dict(variant) for variant in data["variants"]],
        "training_required": data["training_required"],
        "checkpoint_support": data["checkpoint_support"],
        "confidence_support": data["confidence_support"],
        "adapter_capabilities": list(data["adapter_capabilities"]),
        "source_project": data["source"]["project"],
        "license": data["source"]["license"],
    }


# {
#   責務: [main: 指定された manifest ファイルを検査する CLI]
#   処理: [各ファイルを検査し、問題を標準エラーへ出す。全件有効なら 0 を返す]
#   引数: [argv: コマンドライン引数（省略時は sys.argv）]
#   戻り値: [終了コード: 全件有効なら 0、1件でも無効なら 1]
#   副作用: [標準出力・標準エラーへ書く]
# }
def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="AI Technique Manifest v1 を検証します")
    parser.add_argument("files", nargs="+", type=Path, help="検査する manifest の JSON")
    args = parser.parse_args(argv)
    schema = load_schema()
    failed = False
    for path in args.files:
        errors = validate_file(path, schema)
        if errors:
            failed = True
            for line in errors:
                print(line, file=sys.stderr)
        else:
            print(f"OK {path}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
