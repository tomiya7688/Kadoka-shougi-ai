"""learning_core の residual_mlp のチェックポイントを、C++ の Student 推論（student_net.cpp）用のテキストへ書き出す。Issue #313、#428。

形式: KADOKA_EXIT_NET_V1、dims 行、名前付きの配列行（値は10進数）、end 行。
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path
from typing import Dict

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools"))


# {
#   "責務": "テンソルを、名前と件数つきの1行のテキストにする",
#   "引数": {"name": "配列の名前", "tensor": "テンソル"},
#   "戻り値": "1行の文字列"
# }
def row(name: str, tensor) -> str:
    values = tensor.detach().cpu().reshape(-1).tolist()
    return name + " " + str(len(values)) + " " + " ".join(f"{v:.9g}" for v in values)


# {
#   "責務": "残差 MLP の state_dict を、C++ の重みファイルの形式で書く",
#   "処理": ["1: 次元（入力・幅・方策・ブロック数）を state_dict から読む", "2: 入力層、ブロック、ヘッドの順に行を書く"],
#   "引数": {"state": "state_dict", "out_path": "書き出し先", "in_dim": "入力次元", "policy_dim": "方策次元"},
#   "戻り値": "書いた幅とブロック数"
# }
def export_state(state: Dict, out_path: Path, in_dim: int, policy_dim: int):
    width = state["inp.weight"].shape[0]
    depth = len({key.split(".")[1] for key in state if key.startswith("blocks.")})
    lines = ["KADOKA_EXIT_NET_V1", f"dims {in_dim} {width} {policy_dim} {depth}"]
    lines += [row("inp_w", state["inp.weight"]), row("inp_b", state["inp.bias"])]
    for i in range(depth):
        p = f"blocks.{i}."
        lines += [
            row("ln_w", state[p + "0.weight"]), row("ln_b", state[p + "0.bias"]),
            row("w1", state[p + "1.weight"]), row("b1", state[p + "1.bias"]),
            row("w2", state[p + "3.weight"]), row("b2", state[p + "3.bias"]),
        ]
    lines += [
        row("pol_w", state["policy.weight"]), row("pol_b", state["policy.bias"]),
        row("val_w", state["value.0.weight"]), row("val_b", state["value.0.bias"]),
        "end 0",
    ]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return width, depth


# {
#   "責務": "チェックポイント（model を持つ torch ファイル）を読み、重みファイルへ書く",
#   "処理": ["1: torch で weights_only として読む", "2: export_state で書く"],
#   "引数": {"checkpoint": "チェックポイント", "out_path": "書き出し先", "in_dim": "入力次元", "policy_dim": "方策次元"},
#   "戻り値": "(幅, ブロック数)"
# }
def export_checkpoint(checkpoint: Path, out_path: Path, in_dim: int, policy_dim: int):
    import torch

    data = torch.load(checkpoint, map_location="cpu", weights_only=True)
    return export_state(data["model"], out_path, in_dim, policy_dim)


# {
#   "責務": "コマンドラインからチェックポイントを重みファイルへ変換する",
#   "処理": ["1: 引数を読む", "2: export_checkpoint を呼ぶ"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": "終了コード"
# }
def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="residual_mlp のチェックポイントを C++ 推論用の重みへ書く")
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--in-dim", type=int, required=True)
    parser.add_argument("--policy-dim", type=int, required=True)
    args = parser.parse_args(argv)
    width, depth = export_checkpoint(args.checkpoint, args.out, args.in_dim, args.policy_dim)
    print(f"width={width} depth={depth} out={args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
