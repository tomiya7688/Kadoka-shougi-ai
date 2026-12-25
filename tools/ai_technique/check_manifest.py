"""AI手法 Manifest v1 を JSON Schema に照らして検査する（標準ライブラリのみ、Issue #209）。

{
  "責務": "Manifest の例が schema の規則を満たすかを検査し、結果を終了コードで返す",
  "処理": [
    "schema と例のファイルを読み込む",
    "例の各要素を、schema の required / properties / enum / pattern / items / minItems / additionalProperties で検査する",
    "違反を1行ずつ表示し、違反が1件でもあれば終了コード 1 を返す"
  ],
  "引数": "なし（既定の schema と例のパスを使う）。--schema と --examples で差し替え可能",
  "戻り値": "終了コード: 0 は全件合格、1 は違反あり、2 は読み込みの失敗"
}
"""

import argparse
import json
import re
import sys
from pathlib import Path

DEFAULT_DIR = Path(__file__).resolve().parents[2] / "doc" / "ai" / "schemas"
DEFAULT_SCHEMA = DEFAULT_DIR / "ai_technique_manifest_v1.schema.json"
DEFAULT_EXAMPLES = DEFAULT_DIR / "ai_technique_manifest_examples_v1.json"

TYPE_CHECKS = {
    "string": lambda v: isinstance(v, str),
    "boolean": lambda v: isinstance(v, bool),
    "object": lambda v: isinstance(v, dict),
    "array": lambda v: isinstance(v, list),
}


def validate(value, schema, path, errors):
    """
    {
      "責務": "値を schema の部分規則で検査し、違反を errors に追加する",
      "処理": [
        "type と enum を確かめる",
        "文字列なら minLength と pattern を確かめる",
        "配列なら minItems、uniqueItems、items を確かめる",
        "オブジェクトなら required、additionalProperties、properties を再帰で確かめる"
      ],
      "引数": {
        "value": "検査する値",
        "schema": "その値に対する schema の部分",
        "path": "エラー表示用の位置",
        "errors": "違反を追加するリスト"
      },
      "戻り値": "なし（errors への追加で結果を返す）"
    }
    """
    if "type" in schema and not TYPE_CHECKS[schema["type"]](value):
        errors.append(f"{path}: 型が {schema['type']} ではありません")
        return
    if "enum" in schema and value not in schema["enum"]:
        errors.append(f"{path}: 許容されない値 {value!r}")
    if isinstance(value, str):
        if len(value) < schema.get("minLength", 0):
            errors.append(f"{path}: 文字数が不足しています")
        if "pattern" in schema and not re.search(schema["pattern"], value):
            errors.append(f"{path}: 形式が合いません {value!r}")
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            errors.append(f"{path}: 要素数が不足しています")
        if schema.get("uniqueItems") and len({json.dumps(v, sort_keys=True) for v in value}) != len(value):
            errors.append(f"{path}: 重複した要素があります")
        if "items" in schema:
            for index, item in enumerate(value):
                validate(item, schema["items"], f"{path}[{index}]", errors)
    if isinstance(value, dict):
        properties = schema.get("properties", {})
        for key in schema.get("required", []):
            if key not in value:
                errors.append(f"{path}: 必須の項目 {key} がありません")
        if schema.get("additionalProperties") is False:
            for key in value:
                if key not in properties:
                    errors.append(f"{path}: 定義されていない項目 {key}")
        for key, sub in properties.items():
            if key in value:
                validate(value[key], sub, f"{path}.{key}", errors)


def main(argv=None):
    """
    {
      "責務": "既定または指定の schema と例を読み、全件を検査する",
      "処理": [
        "引数を読む",
        "schema と例を JSON として読み込む",
        "例が配列でなければ違反とする",
        "各例を validate で検査し、結果を表示する"
      ],
      "引数": { "argv": "コマンドライン引数（省略時は sys.argv）" },
      "戻り値": "終了コード（0 合格、1 違反、2 読み込み失敗）"
    }
    """
    parser = argparse.ArgumentParser(description="AI手法 Manifest v1 の検査")
    parser.add_argument("--schema", type=Path, default=DEFAULT_SCHEMA)
    parser.add_argument("--examples", type=Path, default=DEFAULT_EXAMPLES)
    args = parser.parse_args(argv)
    try:
        schema = json.loads(args.schema.read_text(encoding="utf-8"))
        examples = json.loads(args.examples.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        print(f"読み込み失敗: {error}", file=sys.stderr)
        return 2
    if not isinstance(examples, list):
        print("例のファイルは配列である必要があります", file=sys.stderr)
        return 1
    errors = []
    for index, manifest in enumerate(examples):
        validate(manifest, schema, f"example[{index}]", errors)
    for line in errors:
        print(line)
    if errors:
        print(f"NG: {len(errors)} 件の違反")
        return 1
    print(f"OK: {len(examples)} 件の Manifest が schema に合格")
    return 0


if __name__ == "__main__":
    sys.exit(main())
