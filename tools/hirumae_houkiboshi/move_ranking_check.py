"""根の手ごとの分布 Value の期待値と駒得の順位を、対局の局面で比べる（#308 の切り分け）。

各局面で、USI エンジン（kadoka_hirumae_houkiboshi）の候補ごとの報告を読み、次を確かめる。
- 報告の期待値が、Python で同じ局面を作って同じモデルで求めた期待値（根の視点）と一致するか（特徴量と反転の検査）
- 駒得が増える手（取る手）を、期待値が高い方に評価しているか（駒得だけの評価との比較）
標準ライブラリと numpy だけを使う（エンジンは subprocess で起動する）。
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Optional

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

import game_replay as gr  # noqa: E402
import learner as ln  # noqa: E402


class MoveRankingError(ValueError):
    """局面の再生やエンジンの報告が読めない時に送出される例外。"""


# {
#   "責務": {"board_after": "開始局面から指定の手数までの盤面と、次の手番を作る"},
#   "処理": ["平手の盤面を作る", "先手から交互に USI の手を適用する", "手数の偶奇から手番を決める"],
#   "引数": {"moves": "開始局面からの USI の手の列", "ply": "適用する手数"},
#   "戻り値": {"board": "盤面", "side": "次の手番（black または white）"},
#   "エラー": {"MoveRankingError": "手が適用できない時に送出される"}
# }
def board_after(moves: list[str], ply: int) -> tuple[gr.Board, str]:
    board = gr.Board.from_sfen_board(gr.STARTPOS_BOARD)
    side = gr.BLACK
    for move in moves[:ply]:
        board.apply_move(move, side)
        side = gr.WHITE if side == gr.BLACK else gr.BLACK
    return board, side


# {
#   "責務": {"engine_report": "エンジンに局面を渡して候補ごとの報告（JSON）を得る"},
#   "処理": ["position startpos moves と go nodes を USI で流す", "info string hirumae_report の行を JSON として読む"],
#   "引数": {"engine": "エンジンの実行ファイル", "moves": "開始局面からの手", "nodes": "候補の上限"},
#   "戻り値": {"report": "報告の辞書"},
#   "エラー": {"MoveRankingError": "報告が無い、または終了コードが 0 でない時に送出される"}
# }
def engine_report(engine: Path, moves: list[str], nodes: int, extra: list[str]) -> dict[str, Any]:
    position = "position startpos" + (" moves " + " ".join(moves) if moves else "")
    text = "\n".join(["usi", *extra, "isready", position, f"go nodes {nodes}", "quit"]) + "\n"
    completed = subprocess.run([str(engine)], input=text, capture_output=True, text=True, timeout=300, check=False)
    if completed.returncode != 0:
        raise MoveRankingError(f"エンジンの終了コードが 0 ではありません: {completed.returncode}")
    lines = [l for l in completed.stdout.splitlines() if l.startswith("info string hirumae_report ")]
    if not lines:
        raise MoveRankingError("hirumae_report の行がありません")
    return json.loads(lines[-1][len("info string hirumae_report "):])


# {
#   "責務": {"run_check": "局面ごとに、エンジンの期待値と Python の期待値を照合し、駒得を取る手が期待値の上で選ばれるかを測る"},
#   "処理": ["対局記録から局面を取る（手数 12・30・50・70）", "エンジンの候補の期待値を読み、Python の期待値（根の視点）と照合する", "駒得が増える手（取る手）がある局面だけ、取る手の期待値と他の手の期待値を比べる", "取る手を選んだ割合と、取る手の期待値の順位を集める"],
#   "引数": {"engine": "エンジン", "games": "対局記録", "checkpoint": "モデル", "positions": "調べる局面数", "nodes": "候補の上限", "search": "探索の方式（root または ab2）"},
#   "戻り値": {"report": "集計の辞書"},
#   "エラー": {"MoveRankingError": "局面や報告が読めない時に送出される"}
# }
def run_check(engine: Path, games: Path, checkpoint: Path, positions: int, nodes: int, search: str) -> dict[str, Any]:
    model, record = ln.load_checkpoint(checkpoint)
    records = gr.load_games(games)
    root_index = gr.SIDE_FEATURES * 2 + 1
    max_diff = 0.0
    checked = 0
    capture_positions = 0
    chosen_capture = 0
    capture_minus_rest: list[float] = []
    best_capture_rank: list[float] = []
    # 局面は対局記録の先頭から、手数 12・30・50・70 の順に取る（局の終わりを超えない）。
    cases = [(rec, ply) for ply in (12, 30, 50, 70) for rec in records]
    for rec, ply in cases[:positions]:
        moves = list(rec["moves"])
        if ply >= len(moves):
            continue
        report = engine_report(engine, moves[:ply], nodes, ["setoption name Search value " + search])
        _, side = board_after(moves, ply)
        current = float(gr.state_features(board_after(moves, ply)[0], side, ply)[root_index]) * gr.MATERIAL_SCALE
        ev_engine = []
        gains = []
        for entry in report["candidates"]:
            child_board, child_side = board_after(moves[:ply] + [entry["move"]], ply + 1)
            feats = gr.state_features(child_board, child_side, ply + 1)
            probs = model.predict_probs(feats[None, :])[0]
            # 子局面は相手の視点なので、根の視点は符号を反転する（支持点の並びを逆にする）。
            ev_python = -float(probs @ ln.SUPPORT)
            max_diff = max(max_diff, abs(float(entry["expected_value"]) - ev_python))
            ev_engine.append(float(entry["expected_value"]))
            # 駒得の増分は根の視点（根の手番の特徴量の駒得）で測る。
            root_view = gr.state_features(child_board, side, ply + 1)
            gains.append(float(root_view[root_index]) * gr.MATERIAL_SCALE - current)
        checked += 1
        ev = np.array(ev_engine)
        gain = np.array(gains)
        chosen_index = [e["move"] for e in report["candidates"]].index(report["chosen"])
        if gain[chosen_index] > 0:
            chosen_capture += 1
        if gain.max() <= 0:
            continue
        capture_positions += 1
        captures = gain > 0
        capture_minus_rest.append(float(np.mean(ev[captures]) - np.mean(ev[~captures])) if (~captures).any() else 0.0)
        order = np.argsort(-ev, kind="mergesort")
        ranks = np.empty(len(ev))
        ranks[order] = np.arange(len(ev))
        best = np.where(gain == gain.max())[0]
        best_capture_rank.append(float(min(ranks[best]) / max(1, len(ev) - 1)))
    return {
        "search": search,
        "checkpoint": checkpoint.name,
        "model_version": record.get("model_version"),
        "positions": checked,
        "max_abs_diff_engine_vs_python_ev": max_diff,
        "positions_with_capture": capture_positions,
        "chosen_is_capture_rate": (chosen_capture / checked) if checked else None,
        "mean_ev_capture_minus_others": float(np.mean(capture_minus_rest)) if capture_minus_rest else None,
        "best_capture_ev_rank_mean_0_top_1_bottom": float(np.mean(best_capture_rank)) if best_capture_rank else None,
    }


# {
#   "責務": {"main": "引数を読み、順位の検査を行い、結果を JSON で出す"},
#   "処理": ["引数（エンジン・対局記録・モデル・局面数・探索）を読む", "run_check で検査する", "出力先があれば書く（無ければ標準出力）"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"status": "正常終了なら 0"},
#   "エラー": {"MoveRankingError": "入力が不正な時に送出される"}
# }
def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="根の手ごとの期待値と駒得の順位を比べる")
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--games", type=Path, required=True)
    parser.add_argument("--checkpoint", type=Path, required=True)
    parser.add_argument("--positions", type=int, default=30)
    parser.add_argument("--nodes", type=int, default=10000)
    parser.add_argument("--search", default="root", choices=["root", "ab2"])
    parser.add_argument("--out", type=Path, default=None)
    args = parser.parse_args(argv)
    report = run_check(args.engine, args.games, args.checkpoint, args.positions, args.nodes, args.search)
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if args.out is not None:
        args.out.write_text(text, encoding="utf-8")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
