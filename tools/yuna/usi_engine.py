#!/usr/bin/env python3
"""ユナの USI エンジン: 生徒モデル（yuna.bundle.v1）の方策で合法手から 1 手を選ぶ（Issue #316）。

tools/usi_match から起動できる USI の標準入出力の実行ファイルです。
探索はせず、生徒の方策が最も高い合法手を返します（価値は選択に使わない）。
起動例: `python3 tools/yuna/usi_engine.py --model <bundle>`
"""

from __future__ import annotations

import argparse

import numpy as np
import sys
from pathlib import Path
from typing import List, Optional

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS) not in sys.path:
    sys.path.insert(0, str(_TOOLS))

import shogi  # noqa: E402

from privileged_distill.firewall import DeployInput  # noqa: E402
from privileged_distill.student import student_fn  # noqa: E402

from yuna.bundle import load_bundle  # noqa: E402
from yuna.config import yuna_schema  # noqa: E402
from yuna.shogi_codec import encode_features, legal_index_map, move_index  # noqa: E402


# {
#   "責務": {"YunaEngine": "USI のコマンドを処理し、生徒の方策で指し手を選ぶ"},
#   "処理": ["position で局面と指し手の履歴を持つ", "go で合法手の方策の最大を bestmove にする"],
#   "引数": {"model_path": "yuna.bundle.v1 のパス"},
#   "戻り値": {},
#   "フィールド": {"board": "現在の局面", "moves": "平手からの指し手（USI）", "history": "指し手の添字の列", "fn": "生徒関数"}
# }
class YunaEngine:
    def __init__(self, model_path: Path, temperature: float = 0.0, seed: int = 0) -> None:
        model, _ = load_bundle(model_path)
        self.fn = student_fn(model)
        self.schema = yuna_schema()
        self.board = shogi.Board()
        self.base_key = ("startpos", "")
        self.moves: List[str] = []
        self.history: List[int] = []
        self.temperature = float(temperature)
        self.rng = np.random.default_rng(seed)

    # {
    #   "責務": {"set_position": "position コマンドの局面と指し手を適用する（失敗時は直前の局面を保つ）"},
    #   "処理": [
    #     "同じ開始局面で指し手が直前の列の延長なら、増えた手だけを作業用の局面に適用する（毎回の再生を避ける）",
    #     "それ以外は開始局面から作業用の局面を作り直す",
    #     "全て適用できた時だけ、現在の局面・履歴を差し替える（途中で不正な手があれば何も変えず、標準エラーに理由を出す）"
    #   ],
    #   "引数": {"args": "position の後の語の列"},
    #   "戻り値": {"ok": "適用できたら true"}
    # }
    def set_position(self, args: List[str]) -> bool:
        if not args:
            return False
        if args[0] == "startpos":
            base_key = ("startpos", "")
            rest = args[1:]
        elif args[0] == "sfen" and len(args) >= 5:
            base_key = ("sfen", " ".join(args[1:5]))
            rest = args[5:]
        else:
            return False
        if rest and rest[0] != "moves":
            return False
        texts = rest[1:] if rest else []
        if base_key == self.base_key and texts[: len(self.moves)] == self.moves:
            return self._apply(self.board, self.history, texts, len(self.moves))
        try:
            board = shogi.Board() if base_key[0] == "startpos" else shogi.Board(base_key[1])
        except ValueError as exc:
            print(f"info string position error: {exc}", file=sys.stderr, flush=True)
            return False
        return self._apply(board, [], texts, 0, base_key=base_key)

    # {
    #   "責務": {"_apply": "指し手の列を局面へ適用し、全て合法なら現在の状態を差し替える"},
    #   "処理": [
    #     "作業用の履歴を複製し、適用する手を 1 手ずつ進める（失敗時に戻せるように適用した手を覚える）",
    #     "texts[start:] を 1 手ずつ合法性を確かめて適用する",
    #     "不正な手があれば、増分の時は適用した手を戻して False、作り直しの時は何も変えない"
    #   ],
    #   "引数": {
    #     "board": "適用先の局面", "history": "適用先の履歴", "texts": "適用後の全体の指し手の列",
    #     "start": "texts のうち適用を始める位置（増分の時は既に適用済みの手数）", "base_key": "作り直す時の開始局面の鍵"
    #   },
    #   "戻り値": {"ok": "全て適用できたら true"}
    # }
    def _apply(self, board, history, texts, start, base_key=None) -> bool:
        work_history = list(history)
        pushed: List[shogi.Move] = []
        for text in texts[start:]:
            try:
                move = shogi.Move.from_usi(text) if text else None
            except ValueError:
                move = None
            if move is None or move not in board.legal_moves:
                print(f"info string illegal move: {text}", file=sys.stderr, flush=True)
                for _ in pushed:
                    board.pop()
                return False
            work_history.append(move_index(move))
            board.push(move)
            pushed.append(move)
        self.board = board
        self.history = work_history
        self.moves = list(texts)
        if base_key is not None:
            self.base_key = base_key
        return True

    # {
    #   "責務": {"best_move": "現在の局面で生徒の方策が最も高い合法手を返す"},
    #   "処理": ["盤面の特徴量を作り、DeployInput を通して方策を得る", "合法手の添字の中で最大の手を選ぶ"],
    #   "引数": {},
    #   "戻り値": {"usi": "指し手の文字列。合法手が無ければ None"}
    # }
    def best_move(self) -> Optional[str]:
        legal = legal_index_map(self.board)
        if not legal:
            return None
        features = encode_features(self.board, self.history, len(self.moves))
        out = self.fn(DeployInput.from_mapping(self.schema, features))
        if self.temperature <= 0.0:
            best = max(legal, key=lambda idx: float(out.policy[idx]))
            return legal[best].usi()
        # 温度付きの選択: 合法手の方策を 1/T 乗して正規化し、乱数で 1 手選ぶ（決定的な循環を避ける。仮の値 #316）
        keys = list(legal)
        probs = np.asarray([float(out.policy[idx]) for idx in keys], dtype=np.float64)
        weights = np.power(np.maximum(probs, 1e-12), 1.0 / self.temperature)
        weights = weights / weights.sum()
        return legal[keys[int(self.rng.choice(len(keys), p=weights))]].usi()


# {
#   "責務": {"serve": "標準入力の USI コマンドを読み、応答を標準出力へ書く"},
#   "処理": ["1 行ずつ読み、usi・isready・position・go・quit を処理する", "知らないコマンドは無視する"],
#   "引数": {"engine": "YunaEngine"},
#   "戻り値": {"code": "終了コード"}
# }
def serve(engine: YunaEngine) -> int:
    for raw in sys.stdin:
        parts = raw.strip().split()
        if not parts:
            continue
        cmd, args = parts[0], parts[1:]
        if cmd == "usi":
            print("id name Yuna", flush=True)
            print("id author Tomiya", flush=True)
            print("usiok", flush=True)
        elif cmd == "isready":
            print("readyok", flush=True)
        elif cmd == "usinewgame":
            engine.set_position(["startpos"])
        elif cmd == "position":
            engine.set_position(args)
        elif cmd == "go":
            move = engine.best_move()
            print(f"bestmove {move if move is not None else 'resign'}", flush=True)
        elif cmd == "quit":
            return 0
    return 0


# {
#   "責務": {"main": "引数のモデルを読み、USI エンジンとして動かす"},
#   "処理": ["--model を読む", "YunaEngine を作って serve する"],
#   "引数": {"argv": "コマンドライン引数"},
#   "戻り値": {"code": "終了コード"}
# }
def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="ユナの USI エンジン")
    parser.add_argument("--model", required=True, help="yuna.bundle.v1 のパス")
    parser.add_argument("--temperature", type=float, default=0.0, help="0 なら最大方策、正なら温度付きサンプリング（既定は 0）")
    parser.add_argument("--seed", type=int, default=0, help="温度付きサンプリングの乱数の種")
    args = parser.parse_args(argv)
    return serve(YunaEngine(Path(args.model), temperature=args.temperature, seed=args.seed))


if __name__ == "__main__":
    sys.exit(main())
