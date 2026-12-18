"""Expert Iteration のゲート通過済みサンプルを learning_core の npz シャードへ変換し、学習器を呼ぶ。

Issue #313（学習器の要件）、#428（learning_core）。
入力は kadoka_exit_gate の出力（KADOKA_EXIT_RESPONSE_V1 のブロック列）。
学習器は tools/learning_core/trainer.py の CLI をそのまま使う。
"""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path
from typing import List, Optional, Sequence

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))

HEADER = "KADOKA_EXIT_RESPONSE_V1"


# {
#   "責務": "16進8桁のビット列を float に戻す（C++ の encode_teacher_response と同じ形式）",
#   "引数": {"hex_text": "16進8桁"},
#   "戻り値": "float"
# }
def hex_to_float(hex_text: str) -> float:
    return struct.unpack("<f", struct.pack("<I", int(hex_text, 16)))[0]


# {
#   "責務": "応答ブロックの列を、特徴量・候補（番号と訪問数）・価値のサンプルに読む",
#   "処理": ["1: ヘッダごとに新しいサンプルを作る", "2: features・value・cand の行を読む"],
#   "引数": {"text": "ブロックの列を連結した文字列"},
#   "戻り値": "サンプル（dict）の列"
# }
def parse_blocks(text: str) -> List[dict]:
    samples: List[dict] = []
    current: Optional[dict] = None
    for line in text.splitlines():
        if line == HEADER:
            current = {"features": [], "cands": [], "value": None}
            samples.append(current)
            continue
        if current is None or not line:
            continue
        cols = line.split("\t")
        if cols[0] == "features":
            current["features"] = [hex_to_float(c) for c in cols[1:]]
        elif cols[0] == "value":
            current["value"] = float(cols[1])
        elif cols[0] == "cand":
            current["cands"].append((int(cols[1]), float(cols[3])))
    return samples


# {
#   "責務": "サンプルを x（特徴量）・pi（訪問数の正規化した方策目標）・v（価値）の配列にする",
#   "処理": ["1: 特徴量の次元を検査する", "2: 候補の訪問数を総和で割って pi に入れる", "3: 価値を v に入れる"],
#   "引数": {"samples": "parse_blocks の結果", "policy_size": "方策の次元", "feature_dim": "特徴量の次元"},
#   "戻り値": "(x, pi, v)"
# }
def to_arrays(samples: Sequence[dict], policy_size: int, feature_dim: int):
    n = len(samples)
    x = np.zeros((n, feature_dim), np.float32)
    pi = np.zeros((n, policy_size), np.float32)
    v = np.zeros(n, np.float32)
    for i, s in enumerate(samples):
        if len(s["features"]) != feature_dim:
            raise ValueError("特徴量の次元が一致しません")
        x[i] = s["features"]
        total = sum(visits for _, visits in s["cands"])
        if not total > 0:
            raise ValueError("訪問数の総和が正ではありません")
        for index, visits in s["cands"]:
            pi[i, index] += visits / total
        v[i] = s["value"]
    return x, pi, v


# {
#   "責務": "配列を rows_per_shard 行ずつ、learning_core の npz シャードとして書く",
#   "処理": ["1: 出力先を作る", "2: 行の塊ごとに shard_NNNN.npz を書く（x・pi・v）"],
#   "引数": {"out_dir": "出力先", "x": "特徴量", "pi": "方策目標", "v": "価値目標", "rows_per_shard": "1ファイルの行数"},
#   "戻り値": "書いたファイルの数"
# }
def write_shards(out_dir: Path, x, pi, v, rows_per_shard: int) -> int:
    out_dir.mkdir(parents=True, exist_ok=True)
    count = 0
    for start in range(0, x.shape[0], rows_per_shard):
        end = min(start + rows_per_shard, x.shape[0])
        with open(out_dir / f"shard_{count:04d}.npz", "wb") as handle:
            np.savez(handle, x=x[start:end], pi=pi[start:end], v=v[start:end])
        count += 1
    return count


# {
#   "責務": "応答ブロックを読み、npz シャードへ書く（出所は出力先のディレクトリで表す）",
#   "処理": ["1: 入力を読む", "2: サンプルを配列にする", "3: シャードを書く"],
#   "引数": {"input_path": "ゲート通過済みの応答（- は標準入力）", "out_dir": "出力先", "policy_size": "方策の次元", "feature_dim": "特徴量の次元", "rows_per_shard": "1ファイルの行数"},
#   "戻り値": "(サンプル数, シャード数)"
# }
def export(input_path: str, out_dir: Path, policy_size: int, feature_dim: int, rows_per_shard: int):
    text = sys.stdin.read() if input_path == "-" else Path(input_path).read_text(encoding="utf-8")
    samples = parse_blocks(text)
    if not samples:
        return 0, 0
    x, pi, v = to_arrays(samples, policy_size, feature_dim)
    return len(samples), write_shards(out_dir, x, pi, v, rows_per_shard)


# {
#   "責務": "learning_core の段階学習（軽量リーグ由来→公式リーグ由来）の CLI を、引数をそのまま渡して呼ぶ",
#   "処理": ["1: 引数を組み立てる", "2: learning_core.trainer.main を呼ぶ"],
#   "引数": {"args": "learning_core の CLI 引数（--light-dir など）"},
#   "戻り値": "終了コード"
# }
def train(args: Sequence[str]) -> int:
    from learning_core.trainer import main as trainer_main

    return trainer_main(list(args))


# {
#   "責務": "export と train の副コマンドを解釈して実行する",
#   "処理": ["1: export なら応答をシャードにする", "2: train なら learning_core の CLI を呼ぶ"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Expert Iteration のサンプルを learning_core で学習する")
    sub = parser.add_subparsers(dest="command", required=True)
    e = sub.add_parser("export", help="ゲート通過済みの応答を npz シャードへ書く")
    e.add_argument("--input", default="-")
    e.add_argument("--out-dir", type=Path, required=True)
    e.add_argument("--policy-size", type=int, required=True)
    e.add_argument("--feature-dim", type=int, required=True)
    e.add_argument("--rows-per-shard", type=int, default=4096)
    sub.add_parser("train", help="learning_core の段階学習を実行する（残りの引数は learning_core へ渡す）")
    known, rest = parser.parse_known_args(argv)
    if known.command == "export":
        samples, shards = export(known.input, known.out_dir, known.policy_size, known.feature_dim, known.rows_per_shard)
        print(f"samples={samples} shards={shards}")
        return 0
    return train(rest if rest else [])


if __name__ == "__main__":
    sys.exit(main())
