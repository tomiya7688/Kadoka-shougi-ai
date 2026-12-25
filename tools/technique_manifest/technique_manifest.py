#!/usr/bin/env python3
"""AI Technique Manifest v1 の schema と検査（標準ライブラリのみを使う）。"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
from pathlib import Path

FORMAT = "kadoka.technique_manifest.v1"
CONFIG_HASH_PREFIX = "sha256:"
VALID_GAMES = frozenset({"othello", "shogi", "tetris"})
INFORMATION_TYPES = frozenset({"perfect", "imperfect", "stochastic"})
ROLES = frozenset({"evaluation", "search", "policy", "training_method", "hybrid"})
LAYERS = frozenset({"raw", "integrated", "full", "any"})
INFERENCE_COSTS = frozenset({"low", "medium", "high"})
TRAINING_COSTS = frozenset({"none", "low", "medium", "high"})
DEVICES = frozenset({"cpu", "gpu"})
SIZE_CLASSES = frozenset({"light", "heavy"})
STOCHASTICITY = frozenset({"deterministic", "seeded", "stochastic"})
REVIEW_STATUSES = frozenset({"not_reviewed", "in_review", "reviewed"})
TOP_LEVEL_KEYS = frozenset(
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
        "io_contract",
        "strengths",
        "failure_modes",
        "source",
        "license",
        "experiment_evidence",
        "compatible_adapter_capabilities",
        "cross_game_review",
    }
)
TECHNIQUE_ID_PATTERN = re.compile(r"^[a-z][a-z0-9_]*$")
VERSION_PATTERN = re.compile(r"^\d+\.\d+\.\d+$")
REPO = Path(__file__).resolve().parents[2]
EXAMPLE_DIR = REPO / "models" / "examples" / "technique_manifests"


# {
#   "責務": {"_is_nonempty_str": "値が空でない文字列かを判定する"},
#   "引数": {"value": "検査する値"},
#   "戻り値": "空でない文字列なら True"
# }
def _is_nonempty_str(value: object) -> bool:
    return isinstance(value, str) and value.strip() != ""


# {
#   "責務": {"_is_member": "値が許可された文字列の列挙値のいずれかかを判定する（配列などは比較しない）"},
#   "引数": {"value": "検査する値", "allowed": "許可された値の集合"},
#   "戻り値": "許可された文字列なら True"
# }
def _is_member(value: object, allowed: frozenset) -> bool:
    return isinstance(value, str) and value in allowed


# {
#   "責務": {"_is_text_list": "値が重複のない文字列の配列かを判定する（空配列は許す）"},
#   "処理": ["list であること、各要素が空でない文字列であること、重複がないことを確かめる"],
#   "引数": {"value": "検査する値"},
#   "戻り値": "条件を満たせば True"
# }
def _is_text_list(value: object) -> bool:
    if not isinstance(value, list):
        return False
    if not all(_is_nonempty_str(item) for item in value):
        return False
    return len(set(value)) == len(value)


# {
#   "責務": {"validate": "TechniqueManifest の値を kadoka.technique_manifest.v1 の規則で検査する"},
#   "処理": [
#     "未知の項目（具体的な checkpoint を含む項目を含む）と欠落項目を検出する",
#     "各項目の型・列挙値を確かめる",
#     "学習の要否と training_cost、hardware の CPU/GPU 対応と variant の整合を確かめる",
#     "cross_game_review の reviewed は applicable_games の範囲で games を持つことを確かめる"
#   ],
#   "引数": {"data": "JSON から読み込んだ値"},
#   "戻り値": "違反の一覧（『TMxxx 項目: 説明』の文字列）。空なら有効"
# }
def validate(data: object) -> list[str]:
    errors: list[str] = []

    def add(code: str, field: str, message: str) -> None:
        errors.append(f"{code} {field}: {message}")

    if not isinstance(data, dict):
        return ["TM001 root: ルートはオブジェクトである必要があります"]

    for key in sorted(set(data) - TOP_LEVEL_KEYS):
        add("TM126", key, "未知の項目です（具体的な checkpoint は manifest に含めず、別に参照します）")
    for key in sorted(TOP_LEVEL_KEYS - set(data)):
        add("TM127", key, "必須項目がありません")

    if data.get("format") != FORMAT:
        add("TM101", "format", f"{FORMAT} である必要があります")

    technique_id = data.get("technique_id")
    if not isinstance(technique_id, str) or not TECHNIQUE_ID_PATTERN.match(technique_id):
        add("TM102", "technique_id", "小文字で始まり、小文字・数字・_ だけの文字列である必要があります")

    version = data.get("version")
    if not isinstance(version, str) or not VERSION_PATTERN.match(version):
        add("TM103", "version", "MAJOR.MINOR.PATCH の形式である必要があります")

    games = data.get("applicable_games")
    games_valid = _is_text_list(games) and len(games) > 0 and set(games) <= VALID_GAMES
    if not games_valid:
        add("TM104", "applicable_games", "1件以上の重複しない game 名（othello、shogi、tetris）が必要です")

    _check_enum(data, "information_type", INFORMATION_TYPES, "TM105", add)
    _check_enum(data, "role", ROLES, "TM106", add)
    _check_enum(data, "layer", LAYERS, "TM107", add)
    _check_bool(data, "training_required", "TM108", add)
    _check_enum(data, "inference_cost", INFERENCE_COSTS, "TM109", add)
    _check_enum(data, "training_cost", TRAINING_COSTS, "TM110", add)

    training_required = data.get("training_required")
    training_cost = data.get("training_cost")
    if isinstance(training_required, bool) and _is_member(training_cost, TRAINING_COSTS):
        if training_required and training_cost == "none":
            add("TM111", "training_cost", "学習が必要な手法は none にできません")
        if not training_required and training_cost != "none":
            add("TM111", "training_cost", "学習が不要な手法は none である必要があります")

    _check_hardware(data.get("hardware"), add)
    _check_enum(data, "stochasticity", STOCHASTICITY, "TM115", add)
    _check_bool(data, "confidence_support", "TM116", add)
    _check_checkpoint_support(data.get("checkpoint_support"), add)

    io_contract = data.get("io_contract")
    if (
        not isinstance(io_contract, dict)
        or set(io_contract) != {"input", "output"}
        or not _is_nonempty_str(io_contract.get("input"))
        or not _is_nonempty_str(io_contract.get("output"))
    ):
        add("TM118", "io_contract", "input と output の空でない文字列を持つオブジェクトである必要があります")

    _check_text_list(data, "strengths", "TM119", add)
    _check_text_list(data, "failure_modes", "TM119", add)

    source = data.get("source")
    if (
        not isinstance(source, dict)
        or set(source) != {"project", "reference"}
        or not _is_nonempty_str(source.get("project"))
        or not _is_nonempty_str(source.get("reference"))
    ):
        add("TM120", "source", "project と reference の空でない文字列を持つオブジェクトである必要があります")

    if not _is_nonempty_str(data.get("license")):
        add("TM121", "license", "空でない文字列（ライセンス名）が必要です")

    _check_experiment_evidence(data.get("experiment_evidence"), add)

    capabilities = data.get("compatible_adapter_capabilities")
    if not _is_text_list(capabilities) or len(capabilities) == 0:
        add("TM123", "compatible_adapter_capabilities", "1件以上の重複しない capability 名が必要です")

    _check_cross_game_review(data.get("cross_game_review"), games if games_valid else None, add)
    return errors


# {
#   "責務": {"_check_enum": "項目の値が許可された列挙値のいずれかかを検査する"},
#   "引数": {"data": "検査対象のオブジェクト", "key": "項目名", "allowed": "許可された値の集合", "code": "違反時の検査コード", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_enum(data: dict, key: str, allowed: frozenset, code: str, add) -> None:
    value = data.get(key)
    if not _is_member(value, allowed):
        add(code, key, "次のいずれかである必要があります: " + ", ".join(sorted(allowed)))


# {
#   "責務": {"_check_bool": "項目の値が真偽値かを検査する"},
#   "引数": {"data": "検査対象のオブジェクト", "key": "項目名", "code": "違反時の検査コード", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_bool(data: dict, key: str, code: str, add) -> None:
    if not isinstance(data.get(key), bool):
        add(code, key, "真偽値である必要があります")


# {
#   "責務": {"_check_text_list": "項目が空でも良い文字列の配列かを検査する"},
#   "引数": {"data": "検査対象のオブジェクト", "key": "項目名", "code": "違反時の検査コード", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_text_list(data: dict, key: str, code: str, add) -> None:
    if not _is_text_list(data.get(key)):
        add(code, key, "重複のない空でない文字列の配列である必要があります（空配列は可）")


# {
#   "責務": {"_check_hardware": "hardware の CPU/GPU 対応と variant（CPU/GPU、light/heavy）の整合を検査する"},
#   "処理": [
#     "cpu_supported、gpu_supported、gpu_required が真偽値であることを確かめる",
#     "CPU も GPU も対応しない、または gpu_required なのに gpu_supported でない場合を拒否する",
#     "variants が1件以上で、device が対応する種類と一致することを確かめる"
#   ],
#   "引数": {"hardware": "hardware の値", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_hardware(hardware: object, add) -> None:
    if not isinstance(hardware, dict):
        add("TM112", "hardware", "オブジェクトである必要があります")
        return
    cpu = hardware.get("cpu_supported")
    gpu = hardware.get("gpu_supported")
    gpu_required = hardware.get("gpu_required")
    if not isinstance(cpu, bool) or not isinstance(gpu, bool) or not isinstance(gpu_required, bool):
        add("TM112", "hardware", "cpu_supported、gpu_supported、gpu_required は真偽値である必要があります")
    elif not cpu and not gpu:
        add("TM113", "hardware", "CPU か GPU の少なくとも一方に対応する必要があります")
    elif gpu_required and not gpu:
        add("TM113", "hardware", "gpu_required が true のときは gpu_supported も true である必要があります")

    variants = hardware.get("variants")
    if not isinstance(variants, list) or len(variants) == 0:
        add("TM114", "hardware.variants", "1件以上の variant が必要です")
        return
    for index, variant in enumerate(variants):
        field = f"hardware.variants[{index}]"
        if (
            not isinstance(variant, dict)
            or not _is_nonempty_str(variant.get("name"))
            or not _is_member(variant.get("device"), DEVICES)
            or not _is_member(variant.get("size_class"), SIZE_CLASSES)
        ):
            add("TM114", field, "name（文字列）、device（cpu/gpu）、size_class（light/heavy）が必要です")
            continue
        supported = cpu if variant["device"] == "cpu" else gpu
        if supported is not True:
            add("TM114", field, "device が hardware の対応（cpu_supported / gpu_supported）と一致しません")


# {
#   "責務": {"_check_checkpoint_support": "checkpoint の対応の有無だけを持つことを検査する"},
#   "処理": [
#     "supported（真偽値）と format だけを持つオブジェクトであることを確かめる",
#     "supported が true のときだけ format（空でない文字列）を持つことを確かめる"
#   ],
#   "引数": {"value": "checkpoint_support の値", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_checkpoint_support(value: object, add) -> None:
    if not isinstance(value, dict) or set(value) != {"supported", "format"}:
        add("TM117", "checkpoint_support", "supported と format だけを持つオブジェクトである必要があります")
        return
    supported = value["supported"]
    if not isinstance(supported, bool):
        add("TM117", "checkpoint_support.supported", "真偽値である必要があります")
    elif supported and not _is_nonempty_str(value["format"]):
        add("TM117", "checkpoint_support.format", "supported が true のときは空でない format が必要です")
    elif not supported and value["format"] is not None:
        add("TM117", "checkpoint_support.format", "supported が false のときは null である必要があります")


# {
#   "責務": {"_check_experiment_evidence": "実験の根拠の配列の形を検査する"},
#   "処理": ["各要素が id と summary の空でない文字列を持つことを確かめる（空配列は可）"],
#   "引数": {"value": "experiment_evidence の値", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_experiment_evidence(value: object, add) -> None:
    if not isinstance(value, list):
        add("TM122", "experiment_evidence", "配列である必要があります")
        return
    for index, item in enumerate(value):
        if (
            not isinstance(item, dict)
            or set(item) != {"id", "summary"}
            or not _is_nonempty_str(item.get("id"))
            or not _is_nonempty_str(item.get("summary"))
        ):
            add("TM122", f"experiment_evidence[{index}]", "id と summary の空でない文字列が必要です")


# {
#   "責務": {"_check_cross_game_review": "ゲーム横断の確認状態と確認済みゲームの整合を検査する"},
#   "処理": [
#     "status と reviewed_games だけを持つオブジェクトであることを確かめる",
#     "reviewed は applicable_games の範囲の1件以上を確認済みとして持つことを確かめる",
#     "reviewed 以外では reviewed_games が空であることを確かめる"
#   ],
#   "引数": {"value": "cross_game_review の値", "games": "applicable_games の配列（不正なら None）", "add": "違反を追加する関数"},
#   "戻り値": "なし（違反は add で記録する）"
# }
def _check_cross_game_review(value: object, games: list | None, add) -> None:
    if not isinstance(value, dict) or set(value) != {"status", "reviewed_games"}:
        add("TM124", "cross_game_review", "status と reviewed_games だけを持つオブジェクトである必要があります")
        return
    status = value["status"]
    reviewed = value["reviewed_games"]
    if status not in REVIEW_STATUSES:
        add("TM124", "cross_game_review.status", "not_reviewed、in_review、reviewed のいずれかである必要があります")
        return
    if not _is_text_list(reviewed) or not set(reviewed) <= VALID_GAMES:
        add("TM124", "cross_game_review.reviewed_games", "game 名の重複のない配列である必要があります")
        return
    if status == "reviewed":
        if len(reviewed) == 0 or (games is not None and not set(reviewed) <= set(games)):
            add("TM124", "cross_game_review.reviewed_games", "reviewed のときは applicable_games の範囲で1件以上必要です")
    elif len(reviewed) != 0:
        add("TM124", "cross_game_review.reviewed_games", "reviewed 以外では空である必要があります")


# {
#   "責務": {"validate_file": "JSON ファイルを読み、TechniqueManifest として検査する"},
#   "処理": ["JSON の読込に失敗したら TM000 として返す", "読めたら validate で検査し、違反の先頭にファイル名を付ける"],
#   "引数": {"path": "検査する JSON ファイルのパス"},
#   "戻り値": "ファイル名付きの違反の一覧。空なら有効"
# }
def validate_file(path: Path) -> list[str]:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return [f"{path}: TM000 {exc}"]
    return [f"{path}: {error}" for error in validate(data)]


# {
#   "責務": {"config_hash": "config を正規化 JSON の SHA-256 にする（KADOKA Best の config_hash と同じ規則の純粋関数）"},
#   "処理": [
#     "config が dict であることを確かめ、NaN・Infinity を含まないことを確かめる",
#     "キーを UTF-8 byte 列の辞書順（Python の文字列順と一致）に並べ、空白なしの JSON を作る",
#     "その JSON を UTF-8 として SHA-256 を計算し、sha256: 接頭辞と小文字16進数64桁で返す"
#   ],
#   "引数": {"config": "キーが文字列の dict（JSON で表せる値だけ）"},
#   "戻り値": "sha256:<64桁の小文字16進数> の文字列",
#   "補足": ["非 ASCII は \\u エスケープせず UTF-8 のまま書く（#209 の既定値）", "空 config {} の値は sha256:44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a"]
# }
def config_hash(config: dict) -> str:
    if not isinstance(config, dict):
        raise TypeError("config は dict である必要があります")
    canonical = json.dumps(
        config,
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
        allow_nan=False,
    )
    digest = hashlib.sha256(canonical.encode("utf-8")).hexdigest()
    return CONFIG_HASH_PREFIX + digest


# {
#   "責務": {"main": "指定した manifest ファイルを検査し、結果を表示する"},
#   "処理": ["引数のファイルを順に validate_file で検査する", "違反を表示し、1件でもあれば終了コード 1 を返す"],
#   "引数": {"paths": "検査するファイルのパス（コマンドライン）", "--examples": "既定の例のディレクトリを検査する"},
#   "戻り値": "正常なら 0、違反があれば 1"
# }
def main() -> int:
    parser = argparse.ArgumentParser(description="Validate kadoka.technique_manifest.v1 files")
    parser.add_argument("paths", nargs="*", type=Path)
    parser.add_argument("--examples", action="store_true", help="既定の例のディレクトリを検査する")
    args = parser.parse_args()

    paths = list(args.paths)
    if args.examples:
        paths.extend(sorted(EXAMPLE_DIR.glob("*.json")))
    if not paths:
        parser.error("検査するファイルを指定してください（または --examples）")

    errors: list[str] = []
    for path in paths:
        errors.extend(validate_file(path))

    for error in errors:
        print(error)
    if errors:
        print(f"Technique manifest check: {len(errors)} error(s)")
        return 1

    print(f"Technique manifest check: OK ({len(paths)} file(s))")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
