#!/usr/bin/env python3
"""番犬ヌーヌーの相手の定跡逸脱の分類（ゲーム非依存、標準ライブラリのみ）。

相手が定跡から外れた経路を、許される変化の内外と、専門側が咎めたかで 3 つに分けます。
局面と着手は不透明な文字列の列として扱います。咎めたかどうかの判定は呼び出し側が与えます。
分割 4（#202）の分類部分です。Dataset Recipe への登録は含みません。
"""

from __future__ import annotations

from enum import Enum
from typing import Sequence


# 逸脱の分類。deviation mining の専用 Dataset の bucket に対応する。
# {
#   "責務": {"DeviationKind": "相手の定跡逸脱を、許される変化の内外と咎めの有無で表す"},
#   "補足": ["CANONICAL は許される変化の中の逸脱、COUNTER は外で咎められたもの、WEIRD は外で咎められなかったもの"]
# }
class DeviationKind(str, Enum):
    CANONICAL = "canonical"
    COUNTER = "counter"
    WEIRD = "weird"


# 経路が、許される変化のいずれかの接頭辞（または同じもの）かを判定する。
# {
#   "責務": {"_is_prefix_of_any": "経路が許される変化の 1 つの接頭辞、または同じ経路かを確かめる"},
#   "引数": {
#     "route": "判定する着手の列",
#     "variations": "許される変化の列の列"
#   },
#   "戻り値": {"matched": "1 つでも接頭辞として含まれれば True"}
# }
def _is_prefix_of_any(route: tuple[str, ...], variations: Sequence[tuple[str, ...]]) -> bool:
    # 変化ごとに、経路が先頭から一致するかを確かめる
    for variation in variations:
        if len(route) <= len(variation) and tuple(variation[: len(route)]) == route:
            return True
    return False


# 逸脱した経路を 3 つの bucket へ分類する。
# {
#   "責務": {"classify_deviation": "逸脱した経路を、許される変化の内外と咎めの有無から canonical / counter / weird に分ける"},
#   "処理": [
#     "経路が空なら失敗にする",
#     "経路が許される変化の接頭辞なら CANONICAL にする",
#     "それ以外で咎められた時は COUNTER、咎められなかった時は WEIRD にする"
#   ],
#   "引数": {
#     "route": "相手が指した着手の列（逸脱後の経路。空でないこと）",
#     "allowed_variations": "正規として扱う変化の列の列",
#     "punished": "専門側が咎めたかどうか（判定は呼び出し側の責務。定義は #202 で決める）"
#   },
#   "戻り値": {"kind": "逸脱の分類（DeviationKind）"},
#   "エラー": {"ValueError": "経路が空の時"},
#   "補足": ["同じ入力には同じ結果を返す。咎めの判定そのものはここでは行わない"]
# }
def classify_deviation(
    route: Sequence[str],
    allowed_variations: Sequence[Sequence[str]],
    punished: bool,
) -> DeviationKind:
    # 逸脱の経路が空では分類できない
    if not route:
        raise ValueError("route は空であってはなりません")
    route_t = tuple(route)
    variations = [tuple(v) for v in allowed_variations]
    # 許される変化の中にある逸脱
    if _is_prefix_of_any(route_t, variations):
        return DeviationKind.CANONICAL
    # 許される変化の外で、咎められたかどうかで分ける
    if punished:
        return DeviationKind.COUNTER
    return DeviationKind.WEIRD
