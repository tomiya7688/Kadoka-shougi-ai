"""AI手法 Manifest v1 から共通 Pool 登録の基本項目を作る入口（標準ライブラリのみ、Issue #205）。

{
  "責務": "Manifest を schema で検査し、TechniqueRegistration の登録に要る基本項目（手法の識別子、層、学習の有無、checkpoint 対応）を返す",
  "処理": [
    "check_manifest.validate で Manifest を schema に照らして検査する",
    "layer が any の Manifest は共通 Pool の層に入らないため拒否する",
    "kind が experimental（学習の個体）の時は supports_checkpoint が true であることを確かめる",
    "設定 hash と探索の制限は含めず、呼び出し側が #208 の DecisionLimits の規則で作る（仕様不足は 4.11）"
  ],
  "引数": "なし（モジュールの関数を呼び出して使う）",
  "戻り値": "なし（関数 to_registration_base の戻り値を参照）"
}
"""

import importlib.util
import json
from pathlib import Path

_TOOL_DIR = Path(__file__).resolve().parent
_SCHEMA_PATH = _TOOL_DIR.parents[1] / "doc" / "ai" / "schemas" / "ai_technique_manifest_v1.schema.json"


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
