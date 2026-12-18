#!/usr/bin/env python3
"""ヒトモドキの測定（Issue #315）。自分の対局（games.jsonl）と保存した重みから、事前学習の効果・探索込みの対局・SIMD の速度を測り、JSON に書く。"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any, Dict, Optional

from learning_core.device import resolve_device

from .cli import load_rows
from .diagnostics import pretrain_experiment, simd_step_benchmark
from .game_record import own_league_records
from .native import PositionTool, benchmark_gemv, load_simd
from .selfplay import play_match
from .train import condition, load_checkpoint
from .usi_tokens import MOVE_VOCAB


# {
#   "責務": {"measure": "事前学習・探索込みの対局・SIMD の速度を測り、結果の辞書を返す"},
#   "処理": [
#     "自分の対局だけを読む",
#     "事前学習の実験（最初から学習 対 事前学習後に追加学習）を行う",
#     "保存した重みで、探索込みの指し手と方策だけの指し手を対局させる",
#     "AVX2 と torch の 1 手・行列ベクトル積の速度を測る"
#   ],
#   "引数": {
#     "games": "games.jsonl のパス",
#     "self_id": "自分の AI ID",
#     "checkpoint": "保存した重みのパス",
#     "epochs": "事前学習の各段階のエポック数",
#     "match_games": "探索側と方策側の対局数",
#     "lam": "探索側の根の価値の重み",
#     "device_name": "auto・cpu・gpu",
#     "lib_path": "AVX2 カーネルの場所",
#     "tool_path": "局面ツールの場所"
#   },
#   "戻り値": {"report": "測定結果の辞書"}
# }
def measure(games: Path, self_id: str, checkpoint: Path, epochs: int, match_games: int, lam: float, device_name: str, lib_path: Optional[str], tool_path: Optional[str]) -> Dict[str, Any]:
    device = resolve_device(device_name)
    rows = load_rows(games)
    own = own_league_records(rows, self_id)
    state, spec, cond_name = load_checkpoint(checkpoint)
    cond = condition(cond_name)
    report: Dict[str, Any] = {"self_id": self_id, "own_games": len(own), "device": device.describe(), "condition": cond_name}
    report["pretrain"] = pretrain_experiment(self_id, own, cond, spec, epochs=epochs, device=device)
    lib = load_simd(lib_path)
    from learning_core.sequence import build_sequence_model

    model = build_sequence_model(spec).to(device.torch_device)
    model.load_state_dict(state)
    model.eval()
    tool = PositionTool(tool_path)
    try:
        report["search_match"] = play_match(model, cond, lib, tool, match_games, lam=lam, seed=0)
        report["policy_only_match"] = play_match(model, cond, lib, tool, match_games, lam=0.0, seed=0)
    finally:
        tool.close()
    report["simd_step"] = simd_step_benchmark(model, lib, own[0], cond, device)
    report["simd_gemv"] = benchmark_gemv(lib, MOVE_VOCAB, spec.width)
    report["lam"] = lam
    return report


# {
#   "責務": {"cross_strength": "探索側（checkpoint）と、相手の重みの方策だけの側を、色を入れ替えて対局させる（周回ごとの強さの比較）"},
#   "処理": ["重みを 2 つ読み、形が同じか確かめる", "探索側は checkpoint、方策だけの側は opponent の重みにする", "play_match に相手のモデルを渡して対局する", "勝敗・引き分けの内訳と平均手数を返す"],
#   "引数": {"checkpoint": "探索側の重み", "opponent": "方策だけの側の重み", "match_games": "局数", "lam": "探索の重み", "device_name": "デバイス名"},
#   "戻り値": {"cross_match": "play_match の結果（score・wins・losses・draws・avg_plies）"},
#   "エラー": {"ValueError": "重みの形が違う"}
# }
def cross_strength(checkpoint: Path, opponent: Path, match_games: int, lam: float, device_name: str, policy_only: bool = False) -> Dict[str, Any]:
    from learning_core.sequence import build_sequence_model

    device = resolve_device(device_name)
    state, spec, cond_name = load_checkpoint(checkpoint)
    opp_state, opp_spec, _ = load_checkpoint(opponent)
    if spec != opp_spec:
        raise ValueError("2 つの重みの形（SequenceSpec）が違うため、対局できません")
    cond = condition(cond_name)
    model = build_sequence_model(spec).to(device.torch_device)
    model.load_state_dict(state)
    model.eval()
    opp = build_sequence_model(spec).to(device.torch_device)
    opp.load_state_dict(opp_state)
    opp.eval()
    lib = load_simd(None)
    tool = PositionTool(None)
    try:
        cross = play_match(model, cond, lib, tool, match_games, lam=lam, seed=0, opp_model=opp, policy_only=policy_only)
    finally:
        tool.close()
    return {"checkpoint": str(checkpoint), "opponent": str(opponent), "lam": lam, "policy_only": policy_only, "cross_match": cross, "device": device.describe()}


# {
#   "責務": {"main": "測定の CLI を実行し、結果を JSON に書く"},
#   "処理": ["引数を読み、measure を呼ぶ", "出力先に JSON を書く"],
#   "引数": {"argv": "引数の列（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功 0、失敗 2）"}
# }
def main(argv: Optional[list] = None) -> int:
    parser = argparse.ArgumentParser(description="ヒトモドキの事前学習・探索込みの対局・速度を測ります。")
    parser.add_argument("--games", required=True, type=Path)
    parser.add_argument("--self-id", default="hitomodoki")
    parser.add_argument("--checkpoint", required=True, type=Path)
    parser.add_argument("--epochs", type=int, default=2)
    parser.add_argument("--match-games", type=int, default=20)
    parser.add_argument("--lam", type=float, default=1.0)
    parser.add_argument("--device", default="auto")
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--opponent", type=Path, default=None, help="指定すると、探索側（checkpoint）と方策だけの相手（この重み）の対局だけを測ります")
    parser.add_argument("--policy-only", action="store_true", help="両側とも方策だけで指す（探索なし）")
    args = parser.parse_args(argv)
    try:
        if args.opponent is not None:
            report = cross_strength(args.checkpoint, args.opponent, args.match_games, args.lam, args.device, args.policy_only)
        else:
            report = measure(args.games, args.self_id, args.checkpoint, args.epochs, args.match_games, args.lam, args.device, None, None)
    except (ValueError, OSError, RuntimeError) as error:
        print(f"失敗: {error}", file=sys.stderr)
        return 2
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
