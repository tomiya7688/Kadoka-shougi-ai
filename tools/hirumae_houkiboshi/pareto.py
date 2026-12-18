#!/usr/bin/env python3
"""真昼のほうき星（#308）の Pareto 評価。候補ごとの指標から、どの候補も上回られない（非劣）組を選ぶ。

強さ（対局の勝率）は実対局の結果が必要なため、この関数は入力の指標を受け取るだけです。
強さの列は、リーグ対局の実測が入った後に指標へ加えます（欠落リストの #308 を参照）。
"""

from __future__ import annotations

import math
from typing import Any, Mapping, Sequence


class ParetoError(ValueError):
    pass


# {
#   "責務": {"pareto_front": "候補の指標から、他の候補に全指標で劣らず 1 つでも優れない（非劣）候補の名前を返す"},
#   "処理": [
#     "各候補に、必要な指標が有限の数で揃っているかを検査する",
#     "名前の重複と、比べる指標が空でないことを検査する",
#     "minimize の指標は小さいほど、maximize の指標は大きいほど良いとして優越を判定する",
#     "同じ指標値の候補は互いに優越しないので、両方を残す"
#   ],
#   "引数": {
#     "rows": "候補の列。各候補は name（文字列）と指標（有限の数）を持つ辞書",
#     "minimize": "小さいほど良い指標名の列（例: 遅延、メモリ、校正誤差）",
#     "maximize": "大きいほど良い指標名の列（例: 強さ）"
#   },
#   "戻り値": {"names": "非劣の候補名の列（入力の順）"},
#   "エラー": {"ParetoError": "候補が空、名前が重複、指標が欠落・非有限、比べる指標が空のとき送出される"}
# }
def pareto_front(
    rows: Sequence[Mapping[str, Any]],
    minimize: Sequence[str],
    maximize: Sequence[str],
) -> list[str]:
    if not rows:
        raise ParetoError("候補が 1 つも無いため、Pareto 評価はできません")
    if not minimize and not maximize:
        raise ParetoError("比べる指標（minimize か maximize）を 1 つ以上指定してください")
    keys = list(minimize) + list(maximize)
    names: list[str] = []
    values: list[tuple[float, ...]] = []
    for row in rows:
        name = row.get("name")
        if not isinstance(name, str) or not name:
            raise ParetoError("各候補には空でない name（文字列）が必要です")
        if name in names:
            raise ParetoError(f"候補名が重複しています: {name}")
        vector: list[float] = []
        for key in keys:
            if key not in row:
                raise ParetoError(f"候補 {name} に指標 {key} がありません")
            value = row[key]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
                raise ParetoError(f"候補 {name} の指標 {key} は有限の数で指定してください")
            vector.append(float(value))
        names.append(name)
        values.append(tuple(vector))
    # 符号を揃える: minimize は負にして、すべて「大きいほど良い」に直す
    sign = [-1.0] * len(minimize) + [1.0] * len(maximize)
    oriented = [tuple(s * v for s, v in zip(sign, vec)) for vec in values]
    front: list[str] = []
    for i, vec in enumerate(oriented):
        dominated = False
        for j, other in enumerate(oriented):
            if i == j:
                continue
            if all(o >= v for o, v in zip(other, vec)) and any(o > v for o, v in zip(other, vec)):
                dominated = True
                break
        if not dominated:
            front.append(names[i])
    return front
