"""画面で選んだ学習テンプレートの JSON を検査し、学習器の設定にする（Issue #66）。

使い方: python3 -m tools.learning_core.template_selection 選択.json [--data 学習.npz --kind resnet --in-shape C H W --policy-dim N]
学習率が "auto" の時は --data などが必要です。学習は実行しません。
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any, Dict, Optional, Sequence

CATALOG_PATH = Path(__file__).resolve().parents[2] / "ui" / "training_template" / "templates.json"
SELECTION_SCHEMA = "kadoka.training_selection"
AUTO = "auto"
# trainer.py（TrainConfig）で実行できる学習方式。TD は共通 Trainer I/F（#43・#211）が未完のため含めない。
RUNNABLE_TRAINERS = ("supervised", "policy_value")
# テンプレートの項目名から TrainConfig の項目名への対応。epochs は学習計画の側で使う。
CONFIG_FIELDS = {"learning_rate": "lr", "batch_size": "batch_size", "weight_decay": "weight_decay",
                 "value_loss_weight": "value_weight"}


# {
#   "責務": {"resolve_selection": "選択 JSON をテンプレートの範囲に照らして検査し、全項目の値を確定する"},
#   "処理": ["schema と版を確認する", "テンプレートを識別子と版で探す", "未指定の項目は既定値にする", "範囲・整数・未知の項目を検査する"],
#   "引数": {"selection": "選択の辞書", "catalog": "templates.json の辞書"},
#   "戻り値": {"resolved": "template と values（学習率は数値か auto）"},
#   "エラー": {"ValueError": "形式・テンプレート・値が不正"}
# }
def resolve_selection(selection: Any, catalog: Dict[str, Any]) -> Dict[str, Any]:
    if not isinstance(selection, dict) or selection.get("schema") != SELECTION_SCHEMA or selection.get("schema_version") != 1:
        raise ValueError("選択 JSON の schema が不正です")
    matches = [t for t in catalog["templates"]
               if t["template_id"] == selection.get("template_id") and t["version"] == selection.get("version")]
    if not matches:
        raise ValueError("未登録のテンプレートです")
    template = matches[0]
    given = selection.get("hyperparameters")
    if not isinstance(given, dict):
        raise ValueError("hyperparameters はオブジェクトである必要があります")
    ranges = {r["name"]: r for r in template["hyperparameters"]}
    unknown = set(given) - set(ranges)
    if unknown:
        raise ValueError(f"未知の項目です: {sorted(unknown)}")
    values: Dict[str, Any] = {}
    for name, r in ranges.items():
        value = given.get(name, r["default_value"])
        if value == AUTO and name == "learning_rate":
            values[name] = AUTO
            continue
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
            raise ValueError(f"{name} は数値である必要があります")
        if not r["minimum"] <= value <= r["maximum"]:
            raise ValueError(f"{name} は範囲外です")
        if r["integer"] and value != int(value):
            raise ValueError(f"{name} は整数である必要があります")
        values[name] = int(value) if r["integer"] else float(value)
    return {"template": template, "values": values}


# {
#   "責務": {"train_config_fields": "確定した値を TrainConfig の引数にする"},
#   "処理": ["実行できる学習方式かを確認する", "項目名を対応させる"],
#   "引数": {"resolved": "resolve_selection の結果（学習率は数値）"},
#   "戻り値": {"fields": "TrainConfig に渡す辞書"},
#   "エラー": {"ValueError": "学習器が未対応の方式（依存 #43・#211）、または学習率が auto のまま"}
# }
def train_config_fields(resolved: Dict[str, Any]) -> Dict[str, Any]:
    trainer = resolved["template"]["trainer_type"]
    if trainer not in RUNNABLE_TRAINERS:
        raise ValueError(f"{trainer} の学習器は未実装です（共通 Trainer I/F: #43・#211）")
    values = resolved["values"]
    if values.get("learning_rate") == AUTO:
        raise ValueError("学習率が auto のままです")
    return {CONFIG_FIELDS[name]: value for name, value in values.items() if name in CONFIG_FIELDS}


# {
#   "責務": {"main": "CLI。選択 JSON を検査し、学習率の auto を推定して設定を JSON で出力する"},
#   "処理": ["選択と一覧を読む", "検査する", "auto ならデータで学習率を推定する", "実行できる方式は TrainConfig の引数も出力する"],
#   "引数": {"argv": "引数列。None なら sys.argv"},
#   "戻り値": {"exit_code": "成功は 0、入力の誤りは 2"}
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="学習テンプレートの選択を確定する")
    parser.add_argument("selection", type=Path)
    parser.add_argument("--data", type=Path, help="x・pi・v を持つ npz（学習率 auto 用）")
    parser.add_argument("--kind", default="resnet")
    parser.add_argument("--in-shape", type=int, nargs=3)
    parser.add_argument("--policy-dim", type=int)
    args = parser.parse_args(argv)
    try:
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        resolved = resolve_selection(json.loads(args.selection.read_text(encoding="utf-8")), catalog)
        values = resolved["values"]
        if values.get("learning_rate") == AUTO:
            if args.data is None or args.in_shape is None or args.policy_dim is None:
                raise ValueError("auto には --data・--in-shape・--policy-dim が必要です")
            if resolved["template"]["trainer_type"] not in RUNNABLE_TRAINERS:
                raise ValueError("この方式の学習率の自動推定は未実装です（#43・#211）")
            # torch が必要な推定は、auto の時だけ読み込む
            import numpy as np

            from .lr_estimator import estimate_learning_rate
            from .models import ModelSpec

            with np.load(args.data) as data:
                values["learning_rate"], _ = estimate_learning_rate(
                    data["x"], data["pi"], data["v"], ModelSpec(args.kind, tuple(args.in_shape), args.policy_dim),
                    batch_size=values.get("batch_size", 256), weight_decay=values.get("weight_decay", 1e-4),
                    value_weight=values.get("value_loss_weight", 1.0),
                )
        output: Dict[str, Any] = {"template_id": resolved["template"]["template_id"],
                                  "version": resolved["template"]["version"], "hyperparameters": values}
        if resolved["template"]["trainer_type"] in RUNNABLE_TRAINERS:
            output["train_config"] = train_config_fields(resolved)
    except (OSError, KeyError, ValueError) as error:
        print(f"入力エラー: {error}", file=sys.stderr)
        return 2
    print(json.dumps(output))
    return 0


if __name__ == "__main__":
    sys.exit(main())
