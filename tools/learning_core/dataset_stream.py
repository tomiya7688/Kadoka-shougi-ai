"""ストレージ上の学習データ（npz ファイル群）を塊で読む。全量をメモリに載せない。

ファイル形式: 1 ファイル = 1 シャード。配列 x（行数, 入力次元）、pi（行数, 方策次元）、v（行数）を持つ。
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
from typing import Iterator, Optional, Sequence

import numpy as np

SOURCE_LIGHT = "light_league"
SOURCE_OFFICIAL = "official_league"
VALID_SOURCES = (SOURCE_LIGHT, SOURCE_OFFICIAL)


# {
#   "責務": {"Chunk": "読み込んだ 1 塊（入力・方策目標・価値目標・出所）を保持する"},
#   "フィールド": {"x": "入力（行数, 入力次元）", "pi": "方策目標（行数, 方策次元）", "v": "価値目標（行数）", "source": "データの出所", "shard": "元ファイルのパス"}
# }
@dataclass(frozen=True)
class Chunk:
    x: np.ndarray
    pi: np.ndarray
    v: np.ndarray
    source: str
    shard: str

    # {
    #   "責務": {"rows": "塊の行数を返す"},
    #   "処理": ["x の先頭次元を返す"],
    #   "引数": {},
    #   "戻り値": {"rows": "行数"}
    # }
    def rows(self) -> int:
        return int(self.x.shape[0])


# {
#   "責務": {"write_shard": "学習データを 1 シャード（npz）として書く"},
#   "処理": ["行数と次元を検査する", "float32 にして保存する"],
#   "引数": {"path": "書き込み先（.npz）", "x": "入力", "pi": "方策目標", "v": "価値目標"},
#   "戻り値": {"path": "書いたパス"},
#   "副作用": {"ファイルシステム": "npz を書く"},
#   "エラー": {"ValueError": "行数の不一致"}
# }
def write_shard(path: Path, x: np.ndarray, pi: np.ndarray, v: np.ndarray) -> Path:
    if not (x.shape[0] == pi.shape[0] == v.shape[0]):
        raise ValueError("x・pi・v の行数が一致しません")
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "wb") as handle:
        np.savez(
            handle,
            x=x.astype(np.float32),
            pi=pi.astype(np.float32),
            v=v.astype(np.float32).reshape(-1),
        )
    return path


# {
#   "責務": {"ShardSet": "同じ出所のシャード群を表し、塊で読み出す"},
#   "フィールド": {"paths": "シャードのパス（読む順の基準）", "source": "出所（light_league / official_league）"},
#   "補足": ["出所は属性として持ち、読んだ塊に付ける"]
# }
class ShardSet:
    # {
    #   "責務": {"__init__": "シャード群と出所を受け取る"},
    #   "処理": ["出所を検査する", "パスを並べて保持する"],
    #   "引数": {"paths": "npz のパス列", "source": "出所"},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "出所が未知"}
    # }
    def __init__(self, paths: Sequence[Path], source: str) -> None:
        if source not in VALID_SOURCES:
            raise ValueError(f"出所が未知です: {source}")
        self.paths = tuple(Path(p) for p in paths)
        self.source = source

    # {
    #   "責務": {"from_directory": "ディレクトリ内の npz を名前順に集めて ShardSet にする"},
    #   "処理": ["指定パターンで列挙し名前順に並べる"],
    #   "引数": {"directory": "ディレクトリ", "source": "出所", "pattern": "glob パターン"},
    #   "戻り値": {"shard_set": "ShardSet"}
    # }
    @classmethod
    def from_directory(cls, directory: Path, source: str, pattern: str = "*.npz") -> "ShardSet":
        return cls(sorted(Path(directory).glob(pattern)), source)

    # {
    #   "責務": {"iter_chunks": "シャードを 1 つずつ開き、chunk_rows 行以下の塊で順に返す"},
    #   "処理": [
    #     "seed があればシャードの順と各シャード内の行順を seed で決めて並べ替える",
    #     "1 シャードだけをメモリに載せる",
    #     "chunk_rows 行ごとに切り出して返す",
    #     "keep_ratio が 1 未満なら各塊から固定数の行を seed で選ぶ"
    #   ],
    #   "引数": {"chunk_rows": "1 塊の最大行数", "seed": "並べ替えの seed。None なら元の順", "keep_ratio": "各塊から残す行の割合（0 超 1 以下）"},
    #   "戻り値": {"chunks": "Chunk を返すイテレータ"},
    #   "補足": ["塊はシャードをまたがない。同じ seed なら同じ順序になる"]
    # }
    def iter_chunks(
        self,
        chunk_rows: int,
        seed: Optional[Sequence[int]] = None,
        keep_ratio: float = 1.0,
    ) -> Iterator[Chunk]:
        if chunk_rows < 1:
            raise ValueError("chunk_rows は 1 以上です")
        if not 0.0 < keep_ratio <= 1.0:
            raise ValueError("keep_ratio は 0 超 1 以下です")
        rng = np.random.default_rng(seed) if seed is not None else None
        order = list(range(len(self.paths)))
        if rng is not None:
            rng.shuffle(order)
        for index in order:
            path = self.paths[index]
            with np.load(path) as data:
                x, pi, v = data["x"], data["pi"], data["v"]
            rows = np.arange(x.shape[0])
            if rng is not None:
                rng.shuffle(rows)
            for start in range(0, len(rows), chunk_rows):
                picked = rows[start : start + chunk_rows]
                if keep_ratio < 1.0:
                    keep = max(1, int(len(picked) * keep_ratio + 0.5))
                    picked = picked[:keep]
                yield Chunk(x[picked], pi[picked], v[picked], self.source, str(path))

    # {
    #   "責務": {"count_rows": "全シャードの総行数を数える"},
    #   "処理": ["シャードを順に開き x の行数を足す"],
    #   "引数": {},
    #   "戻り値": {"rows": "総行数"}
    # }
    def count_rows(self) -> int:
        total = 0
        for path in self.paths:
            with np.load(path) as data:
                total += int(data["x"].shape[0])
        return total
