"""段階学習の規則。軽量リーグ由来のデータを先に学習し、公式リーグ由来を後で重ねる。"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Iterator, List, Sequence, Tuple

from .dataset_stream import Chunk, ShardSet


# {
#   "責務": {"Group": "段階内の 1 つのデータ群と、各塊から使う行の割合を表す"},
#   "フィールド": {"shards": "シャード群", "keep_ratio": "各塊から使う行の割合（0 超 1 以下）"}
# }
@dataclass(frozen=True)
class Group:
    shards: ShardSet
    keep_ratio: float = 1.0


# {
#   "責務": {"Stage": "段階学習の 1 段階（名前・エポック数・データ群）を表す"},
#   "フィールド": {"name": "段階名", "epochs": "エポック数", "groups": "データ群の並び"}
# }
@dataclass(frozen=True)
class Stage:
    name: str
    epochs: int
    groups: Tuple[Group, ...]


# {
#   "責務": {"build_two_stage_plan": "軽量リーグ先行・公式後載せの 2 段階の計画を作る"},
#   "処理": [
#     "軽量シャードがあれば段階 1（軽量のみ）を作る",
#     "公式シャードがあれば段階 2（公式の全行 + 軽量を light_replay_ratio だけ再提示）を作る",
#     "どちらも空なら例外にする"
#   ],
#   "引数": {
#     "light": "軽量リーグ由来のシャード群",
#     "official": "公式リーグ由来のシャード群",
#     "light_epochs": "段階 1 のエポック数",
#     "official_epochs": "段階 2 のエポック数",
#     "light_replay_ratio": "段階 2 で軽量データを再提示する割合（0 以上 1 以下。0 なら再提示しない）"
#   },
#   "戻り値": {"stages": "Stage の一覧（学習する順）"},
#   "エラー": {"ValueError": "エポック数や割合が範囲外、またはデータが無い"},
#   "補足": ["再提示は、公式で学習する間に軽量で覚えた内容を忘れすぎないための混ぜ込み"]
# }
def build_two_stage_plan(
    light: ShardSet,
    official: ShardSet,
    light_epochs: int,
    official_epochs: int,
    light_replay_ratio: float,
) -> List[Stage]:
    if light_epochs < 0 or official_epochs < 0:
        raise ValueError("エポック数は 0 以上です")
    if not 0.0 <= light_replay_ratio <= 1.0:
        raise ValueError("light_replay_ratio は 0 以上 1 以下です")
    stages: List[Stage] = []
    if light.paths and light_epochs > 0:
        stages.append(Stage("light", light_epochs, (Group(light, 1.0),)))
    if official.paths and official_epochs > 0:
        groups = [Group(official, 1.0)]
        if light.paths and light_replay_ratio > 0.0:
            groups.append(Group(light, light_replay_ratio))
        stages.append(Stage("official", official_epochs, tuple(groups)))
    if not stages:
        raise ValueError("学習する段階がありません（データまたはエポック数が空）")
    return stages


# {
#   "責務": {"expand_epochs": "段階を 1 エポックずつの並びに展開する"},
#   "処理": ["各段階をエポック数だけ繰り返す"],
#   "引数": {"stages": "Stage の一覧"},
#   "戻り値": {"epochs": "(段階名, データ群) の一覧。全体のエポック番号は添字"}
# }
def expand_epochs(stages: Sequence[Stage]) -> List[Tuple[str, Tuple[Group, ...]]]:
    return [(s.name, s.groups) for s in stages for _ in range(s.epochs)]


# {
#   "責務": {"iter_epoch_chunks": "1 エポック分の塊を、データ群を交互に混ぜて順に返す"},
#   "処理": ["群ごとに seed 付きで塊の列を作る", "群を 1 塊ずつ交互に取り出す", "短い群が尽きたら残りの群を続ける"],
#   "引数": {"groups": "データ群", "chunk_rows": "塊の最大行数", "epoch_index": "全体のエポック番号", "seed": "全体の seed"},
#   "戻り値": {"chunks": "Chunk を返すイテレータ"},
#   "補足": ["同じ (seed, epoch_index) なら順序は再現する"]
# }
def iter_epoch_chunks(
    groups: Sequence[Group], chunk_rows: int, epoch_index: int, seed: int
) -> Iterator[Chunk]:
    iterators = [
        g.shards.iter_chunks(chunk_rows, seed=[seed, epoch_index, gi], keep_ratio=g.keep_ratio)
        for gi, g in enumerate(groups)
    ]
    while iterators:
        alive = []
        for it in iterators:
            chunk = next(it, None)
            if chunk is not None:
                yield chunk
                alive.append(it)
        iterators = alive
