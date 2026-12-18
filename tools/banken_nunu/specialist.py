#!/usr/bin/env python3
"""専門モデル（SpecialistModel）の軽量な学習と推論。

v1 は局面ごとの着手の出現回数を数える決定的な軽量モデルです（#202 の分割 5）。
NN・木など別の専門モデルは、同じ fit / select_move の I/F で差し替えます。
"""

from __future__ import annotations

from collections import Counter, defaultdict
from typing import Iterable, Mapping, Sequence

# 学習データ 1 件の形式は (局面の識別子, 選ばれた着手)。


# 局面ごとの着手の出現回数を学習する軽量な専門モデル。
# {
#   "責務": {"FrequencySpecialist": "局面ごとに、学習データで選ばれた回数が多い着手を返す"},
#   "フィールド": {"_counts": "局面識別子から着手ごとの出現回数への対応"},
#   "補足": ["学習されていない局面は None を返す（fallback へ回すため）", "同点は着手名の辞書順で決める"]
# }
class FrequencySpecialist:
    # {
    #   "責務": {"__init__": "空の出現回数表で始める"}
    # }
    def __init__(self) -> None:
        self._counts: dict[str, Counter[str]] = defaultdict(Counter)

    # {
    #   "責務": {"fit": "学習データの (局面, 着手) を出現回数に加える"},
    #   "処理": ["各組の着手の回数を 1 増やす"],
    #   "引数": {"samples": "(局面の識別子, 選ばれた着手) の列"},
    #   "副作用": {"_counts": "学習データの分だけ回数を増やす"}
    # }
    def fit(self, samples: Iterable[tuple[str, str]]) -> None:
        for position_id, move in samples:
            self._counts[position_id][move] += 1

    # {
    #   "責務": {"select_move": "合法手の中で、学習上最も多く選ばれた着手を返す"},
    #   "処理": ["局面の回数表を引く", "合法手だけに絞る", "回数の多い順、同点は辞書順で選ぶ"],
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ着手。学習されていない、または合法手が無い時は None"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        table = self._counts.get(position_id)
        if not table:
            return None
        candidates = [(-table[move], move) for move in legal_moves if table[move] > 0]
        if not candidates:
            return None
        return min(candidates)[1]

    # {
    #   "責務": {"to_dict": "学習結果を JSON にできる辞書にする"},
    #   "戻り値": {"state": "局面ごとの着手の回数（キーは辞書順）"}
    # }
    def to_dict(self) -> dict[str, object]:
        return {
            position: {move: count for move, count in sorted(table.items())}
            for position, table in sorted(self._counts.items())
        }

    # {
    #   "責務": {"from_dict": "to_dict の結果から専門モデルを復元する"},
    #   "引数": {"state": "to_dict が作った辞書"},
    #   "戻り値": {"specialist": "復元した専門モデル"}
    # }
    @classmethod
    def from_dict(cls, state: Mapping[str, Mapping[str, int]]) -> "FrequencySpecialist":
        model = cls()
        for position, table in state.items():
            model._counts[position] = Counter({move: int(count) for move, count in table.items()})
        return model


# 学習データから、局面ごとの visit 回数（coverage）を求める。
# {
#   "責務": {"coverage_from_samples": "学習データの局面ごとの visit 回数を数える"},
#   "引数": {"samples": "(局面の識別子, 選ばれた着手) の列"},
#   "戻り値": {"coverage": "局面の識別子から visit 回数への対応"}
# }
def coverage_from_samples(samples: Iterable[tuple[str, str]]) -> dict[str, int]:
    coverage: Counter[str] = Counter()
    for position_id, _move in samples:
        coverage[position_id] += 1
    return dict(coverage)
