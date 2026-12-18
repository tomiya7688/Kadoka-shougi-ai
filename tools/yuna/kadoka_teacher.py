"""特権教師の専門家: Kadoka の USI エンジン（αβ探索）の最善手を教師の方策にする（Issue #316）。

探索の深さの違う 2 つの専門家を TeacherCommittee に入れて合議にします（不一致が難易度になります）。
価値は局の結果（局後の再解析）を使うため、この専門家は学習時だけ使い、本番の入力には使いません。
賢者メリースライム（#16）の専門家に置き換えるまでの暫定の教師です（#16）。
"""

from __future__ import annotations

import subprocess
from dataclasses import dataclass
from typing import List, Optional, Sequence

import numpy as np
import shogi

from privileged_distill.teacher import ExpertOutput

from .shogi_codec import POLICY_DIM, legal_index_map, move_index

# 最善手の確信の割合（残りは合法手へ一様に分ける）。仮の値、#316 実測後に定義
BEST_MASS = 0.9
# 探索のノード上限（教師の計算量の単位）。仮の値、#316 実測後に定義
DEFAULT_NODES = 5000


# {
#   "責務": {"TeacherState": "教師だけが見る局面（指し手の列・局面・局の結果）"},
#   "処理": ["値を保持する"],
#   "引数": {},
#   "戻り値": {},
#   "フィールド": {"moves": "平手からの USI の指し手", "board": "現在の局面", "outcome": "手番側から見た局の結果（勝ち 1・負け -1・分け 0）"}
# }
@dataclass
class TeacherState:
    moves: List[str]
    board: shogi.Board
    outcome: float


# {
#   "責務": {"KadokaSearchExpert": "Kadoka の USI エンジンを 1 つの深さで動かす専門家"},
#   "処理": ["USI エンジンを起動して Depth を設定し、局面ごとに go nodes で最善手を得る", "最善手を確信の高い方策にする"],
#   "引数": {"engine_path": "kadoka_usi_engine の実行ファイル", "depth": "探索の深さ", "nodes": "探索のノード上限"},
#   "戻り値": {},
#   "フィールド": {"name": "専門家の名前", "last_best": "直前の最善手の添字（privileged の記録用）"}
# }
class KadokaSearchExpert:
    def __init__(self, engine_path: str, depth: int, nodes: int = DEFAULT_NODES) -> None:
        if depth < 1:
            raise ValueError("探索の深さは 1 以上です")
        self.name = f"kadoka_depth{depth}"
        self.nodes = nodes
        self.last_best = -1
        self.proc = subprocess.Popen(
            [engine_path],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
            bufsize=1,
        )
        self._send("usi")
        self._expect("usiok")
        self._send(f"setoption name Depth value {depth}")
        self._send("isready")
        self._expect("readyok")

    # {
    #   "責務": {"_send": "USI エンジンへ 1 行送る"},
    #   "処理": ["改行を付けて書き、flush する"],
    #   "引数": {"line": "送る行"},
    #   "戻り値": {}
    # }
    def _send(self, line: str) -> None:
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    # {
    #   "責務": {"_expect": "指定の語で始まる行が来るまで読む"},
    #   "処理": ["行を読み、語で始まれば返す", "EOF なら例外"],
    #   "引数": {"token": "待つ行の先頭の語"},
    #   "戻り値": {"line": "見つけた行"},
    #   "エラー": {"RuntimeError": "エンジンが終了した"}
    # }
    def _expect(self, token: str) -> str:
        while True:
            line = self.proc.stdout.readline()
            if line == "":
                raise RuntimeError(f"{self.name} が終了しました（{token} を待ち中）")
            if line.startswith(token):
                return line.strip()

    # {
    #   "責務": {"bestmove": "平手から指し手を適用した局面の最善手（USI）を返す"},
    #   "処理": ["position startpos moves を送り、go nodes で探索させる", "bestmove の行から手を取る"],
    #   "引数": {"moves": "平手からの USI の指し手"},
    #   "戻り値": {"usi": "最善手（resign なら空文字）"}
    # }
    def bestmove(self, moves: Sequence[str]) -> str:
        pos = "position startpos" + (" moves " + " ".join(moves) if moves else "")
        self._send(pos)
        self._send(f"go nodes {self.nodes}")
        line = self._expect("bestmove")
        token = line.split()[1]
        return "" if token == "resign" else token

    # {
    #   "責務": {"evaluate": "局面の最善手を確信の高い方策と局の結果の価値にして返す"},
    #   "処理": [
    #     "最善手を求め、合法手であることを確かめる",
    #     "最善手に BEST_MASS を、残りを合法手へ一様に割り振って方策にする",
    #     "価値は局の結果を使う（局後の再解析）"
    #   ],
    #   "引数": {"state": "TeacherState", "budget": "残り予算（未使用、コストは 1 で固定）"},
    #   "戻り値": {"output": "ExpertOutput"},
    #   "エラー": {"ValueError": "最善手が合法手でない、または無い"}
    # }
    def evaluate(self, state: TeacherState, budget: float) -> ExpertOutput:
        legal = legal_index_map(state.board)
        best_usi = self.bestmove(state.moves)
        if not best_usi:
            raise ValueError(f"{self.name} が最善手を返しませんでした")
        best_move = shogi.Move.from_usi(best_usi)
        best = move_index(best_move)
        if best not in legal:
            raise ValueError(f"{self.name} の最善手が合法手ではありません: {best_usi}")
        self.last_best = best
        policy = np.zeros(POLICY_DIM, dtype=np.float64)
        rest = (1.0 - BEST_MASS) / len(legal)
        for idx in legal:
            policy[idx] = rest
        policy[best] += BEST_MASS
        policy /= policy.sum()
        return ExpertOutput(name=self.name, policy=policy, value=float(state.outcome), cost=1.0)

    # {
    #   "責務": {"close": "USI エンジンを終了させる"},
    #   "処理": ["quit を送り、プロセスを待つ", "パイプを閉じる"],
    #   "引数": {},
    #   "戻り値": {}
    # }
    def close(self) -> None:
        if self.proc.poll() is None:
            self._send("quit")
            self.proc.wait(timeout=10)
        self.proc.stdin.close()
        self.proc.stdout.close()


__all__ = ["TeacherState", "KadokaSearchExpert", "BEST_MASS", "DEFAULT_NODES"]
