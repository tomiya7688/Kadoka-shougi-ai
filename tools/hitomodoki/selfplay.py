"""ヒトモドキ自身の対局の生成と、リーグの周回（Issue #315）。

対局は、このモデル同士の対局（先後とも同じ重み）で作る。他 AI の棋譜は混ぜない。
着手は合法手の分布から温度つきで選ぶ。盤と持ち駒は局面ツール（C++ の核）から得る。
周回: 現在の重みで対局を生成 → run_fresh_cycle で過去の対局と学習し、新しい対局を保留にして採否 → 採用された重みで次の周回。
"""

from __future__ import annotations

import argparse
import json
import random
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional

import numpy as np

from learning_core.device import Device, resolve_device
from learning_core.sequence import SequenceSpec, build_sequence_model

from .game_record import BOARD_FEATURE_DIM, board_features, validate_record
from .native import load_simd
from .league import run_fresh_cycle
from .native import PositionTool, SimdStep, board_codes_of
from .search import SequenceSession, legal_distribution
from .train import Condition, save_checkpoint
from .targets import pick_index, search_policy
from .usi_tokens import move_id_to_usi, parse_move_id

MAX_PLY = 500  # 1 局の手数の上限（超えたら引き分け）。SequenceSpec の max_len 512 に収まる最大（位置 0 は START）。#315。160 では実測で 172/180 局が上限引き分けになったため変更
TEMPERATURE = 1.0  # 着手の温度（1 は分布どおり）。初期値、Issue #315


# {
#   "責務": {"sample_move": "合法手の分布から温度つきで 1 手を選ぶ"},
#   "処理": ["確率を 1/温度 乗して正規化する", "乱数で 1 手選ぶ"],
#   "引数": {"dist": "(着手 ID, 確率) の列", "temperature": "温度", "rng": "乱数"},
#   "戻り値": {"move_id": "選んだ着手 ID"}
# }
def sample_move(dist: List[tuple], temperature: float, rng: random.Random) -> int:
    ids = [i for i, _ in dist]
    weights = np.array([p ** (1.0 / temperature) for _, p in dist], dtype=np.float64)
    cumulative = np.cumsum(weights / weights.sum())
    index = int(np.searchsorted(cumulative, rng.random(), side="right"))
    return int(ids[min(index, len(ids) - 1)])


# {
#   "責務": {"play_game": "モデル同士で 1 局を指し、対局記録（盤の符号つき）を返す"},
#   "処理": [
#     "局面ツールを平手に戻し、セッションを開始する",
#     "合法手の分布から着手を選び、局面ツールで指す",
#     "1 手ごとに消費時間（そのモデル計算の実時間）を記録する",
#     "終局（詰み・合法手なし・局面ツールの終局）か上限手数で止め、結果を先手から見て記録する"
#   ],
#   "引数": {
#     "game_id": "対局 ID",
#     "self_id": "自分の AI ID（先後とも）",
#     "session": "SequenceSession（モデルと条件を持つ）",
#     "tool": "PositionTool",
#     "rng": "乱数",
#     "max_ply": "手数の上限",
#     "temperature": "着手の温度"
#   },
#   "戻り値": {"record": "対局記録（board_codes つき）"}
# }
def play_game(game_id: str, self_id: str, session: SequenceSession, tool: PositionTool, rng: random.Random, max_ply: int, temperature: float) -> Dict[str, Any]:
    info = tool.send("reset")
    codes = [board_codes_of(info)]
    logits, _ = session.reset(board_features(codes[0]), "black", None)
    moves: List[str] = []
    clocks: List[int] = []
    legal: List[List[str]] = []
    soft: List[Any] = []
    outcome = 0
    while True:
        legal.append(list(info["legal"]))
        soft.append(None)
        if not info["legal"]:
            outcome = 1 if info["side"] == "white" else -1
            break
        if info.get("winner") or info.get("loser"):
            outcome = (1 if info["winner"] == 1 else -1) if info.get("winner") else (-1 if info["loser"] == 1 else 1)
            break
        if len(moves) >= max_ply:
            outcome = 0
            break
        dist = legal_distribution(logits, [parse_move_id(u) for u in info["legal"]])
        probs = search_policy(tool, info, dict(dist))
        soft[-1] = probs
        usi = info["legal"][pick_index(probs, rng.random())]
        info = tool.send("move " + usi)
        moves.append(usi)
        codes.append(board_codes_of(info))
        start = time.perf_counter()
        logits, _ = session.push(usi, board_features(codes[-1]), None, None)
        clocks.append(int(round((time.perf_counter() - start) * 1000.0)))
    return {
        "game_id": game_id,
        "moves": moves,
        "outcome": outcome,
        "start_side": "black",
        "participants": {"black": self_id, "white": self_id},
        "board_codes": codes,
        "clock_ms": clocks,
        "eval_cp": [None] * (len(moves) + 1),
        "legal": legal,
        "policy_soft": [[] if row is None else row for row in soft],
        "private": {},
    }


# {
#   "責務": {"generate_games": "現在の重みでモデル同士の対局を複数作る"},
#   "処理": ["SIMD の step を作る（AVX2 カーネル）", "対局ごとに play_game を呼ぶ", "結果の記録を列にする"],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "model": "CausalSequencePV",
#     "cond": "Condition",
#     "lib": "native.load_simd の結果",
#     "tool": "PositionTool",
#     "n_games": "局数",
#     "seed": "乱数 seed",
#     "max_ply": "手数の上限",
#     "temperature": "着手の温度"
#   },
#   "戻り値": {"records": "対局記録の列"}
# }
def generate_games(self_id: str, model: Any, cond: Condition, lib: Any, tool: PositionTool, n_games: int, seed: int, max_ply: int = MAX_PLY, temperature: float = TEMPERATURE) -> List[Dict[str, Any]]:
    rng = random.Random(seed)
    simd = SimdStep(model, lib)
    session = SequenceSession(model, cond, resolve_device("cpu"), simd)
    return [play_game(f"{self_id}-{seed}-{g}", self_id, session, tool, rng, max_ply, temperature) for g in range(n_games)]


# {
#   "責務": {"write_games": "対局記録を games.jsonl に 1 行 1 局で書く"},
#   "処理": ["各記録を JSON にして 1 行ずつ書く"],
#   "引数": {"path": "出力先", "records": "対局記録の列", "append": "追記するか"},
#   "戻り値": {"count": "書いた局数"}
# }
def write_games(path: Path, records: List[Dict[str, Any]], append: bool) -> int:
    mode = "a" if append else "w"
    with path.open(mode, encoding="utf-8") as f:
        for record in records:
            f.write(json.dumps(record, ensure_ascii=False) + "\n")
    return len(records)


# {
#   "責務": {"choose_search_move": "合法手ごとに 1 手先を読み、方策の対数と子局面の価値で着手を選ぶ（探索込みの指し手）"},
#   "処理": [
#     "各合法手を局面ツールで指し、子局面の盤面を得て、セッションを分岐して 1 手進める",
#     "子局面の価値は次の手番から見た値なので、根から見ると符号を反転する",
#     "方策の対数から lam 倍の根の価値を引いた点数が最大の手を選ぶ（同点は着手 ID の小さい方）",
#     "局面ツールの undo で元に戻す"
#   ],
#   "引数": {
#     "session": "現在の局面の SequenceSession",
#     "tool": "PositionTool（現在の局面にいる）",
#     "info": "現在の局面の応答（legal を含む）",
#     "logits": "現在の局面の方策ロジット",
#     "lam": "根の価値の重み。0 なら方策だけ。初期値、Issue #315"
#   },
#   "戻り値": {"usi": "選んだ着手（USI）"}
# }
def choose_search_move(session: SequenceSession, tool: PositionTool, info: Dict[str, Any], logits: np.ndarray, lam: float) -> str:
    legal = info["legal"]
    ids = [parse_move_id(u) for u in legal]
    dist = dict(legal_distribution(logits, ids))
    scores: Dict[int, float] = {}
    for usi, move_id in zip(legal, ids):
        if lam == 0.0:
            scores[move_id] = float(np.log(max(dist[move_id], 1e-12)))
            continue
        after = tool.send("move " + usi)
        child = session.fork()
        _, child_value = child.push(usi, board_features(board_codes_of(after)), None, None)
        tool.send("undo")
        scores[move_id] = float(np.log(max(dist[move_id], 1e-12))) - lam * child_value
    best = max(scores, key=lambda m: (scores[m], -m))
    return move_id_to_usi(best)


# {
#   "責務": {"play_match": "探索込みの指し手と方策だけの指し手を、同じ重みで色を入れ替えて対局させる"},
#   "処理": [
#     "各局で、探索側の色を交互にする",
#     "手番が探索側なら choose_search_move、そうでなければ方策だけで指す",
#     "終局の判定と上限手数は play_game と同じ",
#     "探索側の勝ち 1、引き分け 0.5、負け 0 で集計する"
#   ],
#   "引数": {
#     "model": "CausalSequencePV",
#     "cond": "Condition",
#     "lib": "SIMD カーネル",
#     "tool": "PositionTool",
#     "n_games": "局数（偶数が望ましい。色を交互にする）",
#     "lam": "探索側の根の価値の重み",
#     "seed": "乱数 seed",
#     "max_ply": "手数の上限"
#   },
#   "戻り値": {"score": "探索側の得点率（0〜1）", "wins": "探索側の勝ち", "losses": "負け", "draws": "引き分け", "avg_plies": "平均手数"}
# }
def play_match(model: Any, cond: Condition, lib: Any, tool: PositionTool, n_games: int, lam: float, seed: int, max_ply: int = MAX_PLY, opp_model: Any = None, policy_only: bool = False) -> Dict[str, Any]:
    rng = random.Random(seed)
    simd = SimdStep(model, lib)
    session = SequenceSession(model, cond, resolve_device("cpu"), simd)
    opp_session = session if opp_model is None else SequenceSession(opp_model, cond, resolve_device("cpu"), SimdStep(opp_model, lib))
    wins = losses = draws = 0
    plies_total = 0
    for g in range(n_games):
        search_side = "black" if g % 2 == 0 else "white"
        info = tool.send("reset")
        logits, _ = session.reset(board_features(board_codes_of(info)), "black", None)
        opp_logits = logits if opp_session is session else opp_session.reset(board_features(board_codes_of(info)), "black", None)[0]
        moves = 0
        result = 0.0
        while True:
            if not info["legal"]:
                result = 0.0 if info["side"] == search_side else 1.0
                break
            if info.get("winner") or info.get("loser"):
                winner = info["winner"] or (3 - info["loser"])
                result = 1.0 if (winner == 1) == (search_side == "black") else 0.0
                break
            if moves >= max_ply:
                result = 0.5
                break
            if policy_only:
                side_logits = logits if info["side"] == search_side else opp_logits
                dist = legal_distribution(side_logits, [parse_move_id(u) for u in info["legal"]])
                usi = move_id_to_usi(sample_move(dist, TEMPERATURE, rng))
            elif info["side"] == search_side:
                usi = choose_search_move(session, tool, info, logits, lam)
            else:
                dist = legal_distribution(opp_logits, [parse_move_id(u) for u in info["legal"]])
                usi = move_id_to_usi(sample_move(dist, TEMPERATURE, rng))
            info = tool.send("move " + usi)
            logits, _ = session.push(usi, board_features(board_codes_of(info)), None, None)
            if opp_session is not session:
                opp_logits = opp_session.push(usi, board_features(board_codes_of(info)), None, None)[0]
            else:
                opp_logits = logits
            moves += 1
        plies_total += moves
        if result == 1.0:
            wins += 1
        elif result == 0.0:
            losses += 1
        else:
            draws += 1
    total = wins + losses + draws
    return {
        "score": (wins + 0.5 * draws) / total,
        "wins": wins,
        "losses": losses,
        "draws": draws,
        "avg_plies": plies_total / total,
    }


# {
#   "責務": {"league_loop": "生成・学習・採否を周回し、採用された重みを次へ渡す"},
#   "処理": [
#     "各周回で、現在の重みから対局を生成する（自分の対局だけ）",
#     "run_fresh_cycle で、新しい対局を保留にして学習と採否を決める",
#     "採用なら重みを更新し、対局と報告を追記する",
#     "最後の重みをチェックポイントに保存する"
#   ],
#   "引数": {
#     "self_id": "自分の AI ID",
#     "cond": "Condition",
#     "spec": "SequenceSpec",
#     "lib": "SIMD カーネル",
#     "tool": "PositionTool",
#     "games_path": "対局の出力先（games.jsonl）",
#     "checkpoint": "最後の重みの保存先",
#     "cycles": "周回数",
#     "games_per_cycle": "周回ごとの局数",
#     "epochs": "周回ごとのエポック数",
#     "device": "Device。None なら auto",
#     "max_ply": "手数の上限"
#   },
#   "戻り値": {"reports": "周回ごとの報告（対局数・保留・採否）"},
#   "エラー": {"ValueError": "対局が 2 局未満で学習できない"}
# }
def league_loop(
    self_id: str,
    cond: Condition,
    spec: SequenceSpec,
    lib: Any,
    tool: PositionTool,
    games_path: Path,
    checkpoint: Path,
    cycles: int,
    games_per_cycle: int,
    epochs: int,
    device: Optional[Device] = None,
    max_ply: int = MAX_PLY,
    batch_size: int = 8,
) -> Dict[str, Any]:
    import torch

    dev = device if device is not None else resolve_device()
    torch.manual_seed(0)
    model = build_sequence_model(spec).to(dev.torch_device)
    state: Optional[Dict[str, Any]] = None
    reports: List[Dict[str, Any]] = []
    pool: List[Dict[str, Any]] = []
    for cycle in range(cycles):
        if state is not None:
            model.load_state_dict(state)
        model.eval()
        records = generate_games(self_id, model, cond, lib, tool, games_per_cycle, seed=1000 * cycle + 7, max_ply=max_ply)
        write_games(games_path, records, append=cycle > 0)
        checked = [validate_record(r, BOARD_FEATURE_DIM) for r in records]
        result = run_fresh_cycle(self_id, pool, checked, cond, spec, state, epochs=epochs, seed=cycle, device=dev, batch_size=batch_size)
        pool.extend(checked)
        state = result["state"]
        save_checkpoint(checkpoint.with_name(f"{checkpoint.stem}_c{cycle + 1}.pt"), state, spec, cond)
        reports.append({k: v for k, v in result["report"].items() if k != "history"})
    save_checkpoint(checkpoint, state, spec, cond)
    return {"reports": reports, "games": len(pool)}


# {
#   "責務": {"main": "自己対局のリーグ周回を CLI で実行する"},
#   "処理": ["引数を読み、局面ツールと SIMD カーネルを起動する", "league_loop を回し、結果を JSON で標準出力に書く"],
#   "引数": {"argv": "引数の列（None なら sys.argv）"},
#   "戻り値": {"code": "終了コード（成功 0、失敗 2）"}
# }
def main(argv: Optional[List[str]] = None) -> int:
    from .train import condition
    from .train import make_spec

    parser = argparse.ArgumentParser(description="ヒトモドキの自己対局でリーグ周回を回します。")
    parser.add_argument("--self-id", default="hitomodoki")
    parser.add_argument("--condition", default="full")
    parser.add_argument("--cycles", type=int, default=2)
    parser.add_argument("--games-per-cycle", type=int, default=20)
    parser.add_argument("--epochs", type=int, default=2)
    parser.add_argument("--max-ply", type=int, default=MAX_PLY)
    parser.add_argument("--device", default="auto")
    parser.add_argument("--out-dir", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        args.out_dir.mkdir(parents=True, exist_ok=True)
        spec = make_spec(BOARD_FEATURE_DIM)
        cond = condition(args.condition)
        lib = load_simd()
        tool = PositionTool()
        try:
            result = league_loop(
                args.self_id, cond, spec, lib, tool, args.out_dir / "games.jsonl",
                args.out_dir / "checkpoint.pt", args.cycles, args.games_per_cycle, args.epochs,
                resolve_device(args.device), args.max_ply,
            )
        finally:
            tool.close()
    except (ValueError, OSError, RuntimeError) as error:
        print(f"失敗: {error}", file=sys.stderr)
        return 2
    (args.out_dir / "league_report.json").write_text(json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True), encoding="utf-8")
    print(json.dumps({"games": result["games"], "cycles": len(result["reports"])}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
