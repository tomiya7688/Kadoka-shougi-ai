"""AI手法 Manifest v1 から共通 Pool の登録情報を作る入口（標準ライブラリのみ、Issue #205・#209）。

{
  "責務": "Manifest を schema で検査し、TechniqueRegistration の基本項目と、設定 hash を含む登録情報を返す",
  "処理": [
    "check_manifest.validate で Manifest を schema に照らして検査する",
    "layer が any の Manifest は共通 Pool の層に入らないため拒否する",
    "kind が experimental（学習の個体）の時は supports_checkpoint が true であることを確かめる",
    "設定 hash は #208 の DecisionLimits の規則で作り、KADOKA Best の config_hash の規則で計算する"
  ],
  "引数": "なし（モジュールの関数を呼び出して使う）",
  "戻り値": "なし（関数 to_registration_base と to_registration の戻り値を参照）"
}
"""

import importlib.util
import json
from pathlib import Path

_TOOL_DIR = Path(__file__).resolve().parent
_SCHEMA_PATH = _TOOL_DIR.parents[1] / "doc" / "ai" / "schemas" / "ai_technique_manifest_v1.schema.json"
_HASHER_PATH = _TOOL_DIR.parent / "technique_manifest" / "technique_manifest.py"
_LIMITS_PREFIX = "limits."


def _load_checker():
    """
    {
      "責務": "同じディレクトリの check_manifest.py を読み込み、schema 検査の validate を取り出す",
      "処理": [
        "check_manifest.py のパスから importlib でモジュールを作る",
        "モジュールを実行して validate を返す"
      ],
      "引数": "なし",
      "戻り値": "check_manifest モジュール（validate と DEFAULT_SCHEMA を持つ）"
    }
    """
    spec = importlib.util.spec_from_file_location("check_manifest", _TOOL_DIR / "check_manifest.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


_CHECKER = _load_checker()


def _load_config_hash():
    """
    {
      "責務": "tools/technique_manifest の config_hash（KADOKA Best と同じ規則）を取り出す",
      "処理": [
        "technique_manifest.py のパスから importlib でモジュールを作る",
        "モジュールを実行して config_hash を返す"
      ],
      "引数": "なし",
      "戻り値": "config_hash 関数"
    }
    """
    spec = importlib.util.spec_from_file_location("technique_manifest_hash", _HASHER_PATH)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.config_hash


_CONFIG_HASH = _load_config_hash()


def manifest_errors(manifest: object) -> list[str]:
    """
    {
      "責務": "Manifest を schema に照らして検査し、違反の一覧を返す",
      "処理": [
        "schema を読み込む",
        "check_manifest.validate で全項目を検査する"
      ],
      "引数": {
        "manifest": "JSON から読み込んだ Manifest の値（dict を想定する）"
      },
      "戻り値": "違反の文字列の一覧。空なら schema に合格"
    }
    """
    schema = json.loads(_SCHEMA_PATH.read_text(encoding="utf-8"))
    errors: list[str] = []
    _CHECKER.validate(manifest, schema, "manifest", errors)
    return errors


def to_registration_base(manifest: dict) -> dict:
    """
    {
      "責務": "検査済みの Manifest から、TechniqueRegistration の登録に要る基本項目を作る",
      "処理": [
        "manifest_errors で schema 違反がないことを確かめ、違反があれば ValueError にする",
        "layer が any なら ValueError にする（共通 Pool の層は raw・integrated・full）",
        "kind が experimental なら学習の個体とし、supports_checkpoint が true でなければ ValueError にする",
        "technique_id、layer、is_learning、supports_checkpoint を返す"
      ],
      "引数": {
        "manifest": "検査する Manifest（dict）"
      },
      "戻り値": {
        "technique_id": "family.technique@version の文字列",
        "layer": "raw・integrated・full のいずれか",
        "is_learning": "kind が experimental なら true（Pure と Reference は区別できない。仕様不足は 4.11）",
        "supports_checkpoint": "checkpoint の保存と再開に対応するか"
      },
      "エラー": "schema 違反、layer が any、学習の個体で checkpoint に非対応の時は ValueError",
      "補足": [
        "設定 hash（search・orchestrator・time_control）は含めない。#208 の DecisionLimits の規則で決めるまで仮の値を作らない"
      ]
    }
    """
    errors = manifest_errors(manifest)
    if errors:
        raise ValueError("; ".join(errors))
    if manifest["layer"] == "any":
        raise ValueError("layer が any の Manifest は共通 Pool へ登録できません（raw・integrated・full のいずれかが必要です）")
    is_learning = manifest["kind"] == "experimental"
    supports_checkpoint = manifest["supports_checkpoint"]
    if is_learning and not supports_checkpoint:
        raise ValueError("kind が experimental の学習の個体は supports_checkpoint が true である必要があります")
    return {
        "technique_id": manifest["technique_id"],
        "layer": manifest["layer"],
        "is_learning": is_learning,
        "supports_checkpoint": supports_checkpoint,
    }


def _require_string_map(name: str, config: object) -> None:
    """
    {
      "責務": "設定 hash の入力が、キーと値がともに文字列の平らな dict であることを確かめる",
      "処理": ["dict であることと、全てのキーと値が str であることを確かめる"],
      "引数": {"name": "エラー表示に使う引数名", "config": "検査する値"},
      "戻り値": "なし",
      "エラー": "dict でない、またはキー・値に文字列でないものがある時は ValueError"
    }
    """
    if not isinstance(config, dict) or not all(
        isinstance(key, str) and isinstance(value, str) for key, value in config.items()
    ):
        raise ValueError(f"{name} はキーと値が文字列の dict である必要があります")


def limit_config(time_limit_ms: int | None, node_limit: int | None, depth_limit: int | None) -> dict[str, str]:
    """
    {
      "責務": "DecisionLimits の制限を、設定 hash の入力（文字列の map）にする（#208 の規則）",
      "処理": [
        "未指定（None）の制限はキーを入れない",
        "指定した値が 0 以上の整数であることを確かめ、10進の文字列にする"
      ],
      "引数": {
        "time_limit_ms": "時間の上限（ミリ秒）。None は上限なし",
        "node_limit": "評価ノード数の上限。None は上限なし",
        "depth_limit": "探索深さの上限。None は上限なし"
      },
      "戻り値": "limits.time_limit_ms などのキーと10進の文字列の dict",
      "エラー": "整数でない値（真偽値を含む）や負の値は ValueError"
    }
    """
    config: dict[str, str] = {}
    for name, value in (
        ("time_limit_ms", time_limit_ms),
        ("node_limit", node_limit),
        ("depth_limit", depth_limit),
    ):
        if value is None:
            continue
        if type(value) is not int or value < 0:
            raise ValueError(f"{name} は 0 以上の整数か None である必要があります")
        config[_LIMITS_PREFIX + name] = str(value)
    return config


def to_registration(
    manifest: dict,
    *,
    technique_class: str,
    technique_config: dict[str, str],
    orchestrator_config: dict[str, str] | None = None,
    time_limit_ms: int | None = None,
    node_limit: int | None = None,
    depth_limit: int | None = None,
    checkpoint_id: str = "",
    checkpoint_version: str = "",
) -> dict[str, str]:
    """
    {
      "責務": "Manifest と登録する個体の設定から、TechniqueRegistration の全項目を作る",
      "処理": [
        "to_registration_base で Manifest を検査する",
        "呼び出し側が指定した technique_class と、Manifest の学習の有無が合うことを確かめる",
        "学習の個体だけが checkpoint の識別子と版を持つことを確かめる",
        "search は制限と手法の設定、time_control は制限だけ、orchestrator は orchestrator の設定（なければ空）を hash にする"
      ],
      "引数": {
        "manifest": "Manifest（dict）",
        "technique_class": "pure・reference・learning のいずれか。Pure と Reference は Manifest から導かないため呼び出し側が指定する",
        "technique_config": "手法を構築する時に固定する設定（固定の seed を含む）。キーは limits. で始めない",
        "orchestrator_config": "orchestrator の設定。なければ None",
        "time_limit_ms": "登録する個体の既定の時間の上限（ミリ秒）。None は上限なし",
        "node_limit": "登録する個体の既定のノード数の上限。None は上限なし",
        "depth_limit": "登録する個体の既定の深さの上限。None は上限なし",
        "checkpoint_id": "学習の個体の checkpoint の識別子。それ以外は空",
        "checkpoint_version": "学習の個体の checkpoint の版。それ以外は空"
      },
      "戻り値": "C++ の TechniqueRegistration のフィールドと同じ名前の dict",
      "エラー": "Manifest の違反、分類や checkpoint の不一致、設定や制限の不正は ValueError"
    }
    """
    base = to_registration_base(manifest)
    allowed = ("learning",) if base["is_learning"] else ("pure", "reference")
    if technique_class not in allowed:
        raise ValueError(f"この Manifest の technique_class は {'・'.join(allowed)} である必要があります")
    if base["is_learning"]:
        if not checkpoint_id or not checkpoint_version:
            raise ValueError("学習の個体には checkpoint_id と checkpoint_version が必要です")
    elif checkpoint_id or checkpoint_version:
        raise ValueError("pure・reference の個体は checkpoint を持てません")

    orchestrator = {} if orchestrator_config is None else orchestrator_config
    _require_string_map("technique_config", technique_config)
    _require_string_map("orchestrator_config", orchestrator)
    if any(key.startswith(_LIMITS_PREFIX) for key in technique_config):
        raise ValueError("technique_config のキーは limits. で始められません")
    limits = limit_config(time_limit_ms, node_limit, depth_limit)

    return {
        "technique_id": base["technique_id"],
        "technique_class": technique_class,
        "layer": base["layer"],
        "checkpoint_id": checkpoint_id,
        "checkpoint_version": checkpoint_version,
        "search_config_hash": _CONFIG_HASH({**technique_config, **limits}),
        "orchestrator_config_hash": _CONFIG_HASH(orchestrator),
        "time_control_config_hash": _CONFIG_HASH(limits),
    }
