"""情報集合キーを数値の特徴量にする。ゲームごとの手作業の特徴は使わず、キーの形だけに頼る。

キーは「欄を ':' で区切り、最後の欄が系列（履歴）」の形を前提とする。最後以外の欄は種類ごとの one-hot、
最後の欄は位置ごとの文字の one-hot にする。語彙は game tree の全情報集合キーから作る。
"""

from __future__ import annotations

from typing import List, Sequence

import numpy as np


# {
#   "責務": {"KeyFeaturizer": "情報集合キーを固定長の特徴ベクトルにする"},
#   "フィールド": {
#     "field_vocab": "最後以外の欄ごとの語彙（値の一覧）", "chars": "系列で使う文字の一覧",
#     "seq_len": "系列の最大長", "dim": "特徴量の次元"
#   },
#   "補足": ["語彙にない値は全て 0 のベクトルになる（未知の情報集合を黙って別物に割り当てない）"]
# }
class KeyFeaturizer:
    # {
    #   "責務": {"__init__": "全キーから語彙と次元を決める"},
    #   "処理": ["キーを ':' で分ける", "最後以外の欄の語彙と、最後の欄の文字と最大長を集める"],
    #   "引数": {"keys": "game tree の全情報集合キー"},
    #   "戻り値": [],
    #   "エラー": {"ValueError": "キーの欄数が揃っていない"}
    # }
    def __init__(self, keys: Sequence[str]) -> None:
        split = [k.split(":") for k in keys]
        fields = {len(s) for s in split}
        if len(fields) != 1:
            raise ValueError("情報集合キーの欄数が揃っていません")
        n_fields = fields.pop()
        self.field_vocab: List[List[str]] = [
            sorted({s[i] for s in split}) for i in range(n_fields - 1)
        ]
        self.chars = sorted({c for s in split for c in s[-1]})
        self.seq_len = max(len(s[-1]) for s in split)
        self.dim = sum(len(v) for v in self.field_vocab) + self.seq_len * max(1, len(self.chars))

    # {
    #   "責務": {"encode": "1つのキーを特徴ベクトルにする"},
    #   "処理": ["最後以外の欄を one-hot にする", "系列を位置ごとの one-hot にする"],
    #   "引数": {"key": "情報集合キー"},
    #   "戻り値": {"vector": "float32 の (dim,)"}
    # }
    def encode(self, key: str) -> np.ndarray:
        parts = key.split(":")
        out = np.zeros(self.dim, dtype=np.float32)
        offset = 0
        for vocab, value in zip(self.field_vocab, parts[:-1]):
            if value in vocab:
                out[offset + vocab.index(value)] = 1.0
            offset += len(vocab)
        width = max(1, len(self.chars))
        for position, ch in enumerate(parts[-1][: self.seq_len]):
            if ch in self.chars:
                out[offset + position * width + self.chars.index(ch)] = 1.0
        return out

    # {
    #   "責務": {"encode_all": "キーの一覧を特徴行列にする"},
    #   "処理": ["encode を順に呼んで積む"],
    #   "引数": {"keys": "情報集合キーの一覧"},
    #   "戻り値": {"matrix": "float32 の (件数, dim)"}
    # }
    def encode_all(self, keys: Sequence[str]) -> np.ndarray:
        return np.stack([self.encode(k) for k in keys])
