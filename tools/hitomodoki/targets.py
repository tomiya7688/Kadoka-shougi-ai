"""方策の目標を作る（Issue #315）。

ランダムに近い方策の着手からは学習の信号が取れないため、各局面の合法手を 1 手先読みで評価し、
その結果を方策の目標（合法手の上の確率）にする。評価は駒割りと終局（詰み・勝ち負け）だけで、
価値の出力や他 AI の棋譜は使わない。
"""

from __future__ import annotations

import math
from typing import Any, Dict, List, Sequence

from .native import board_codes_of
from .usi_tokens import parse_move_id

BETA = 1.0  # 駒割り 1 点（歩 1 点）を方策の対数確率の何 nat に当てるか。初期値、Issue #315
MATE_BONUS = 30.0  # 終局の勝ち（+）・負け（-）の点。初期値、Issue #315
TAU = 1.0  # 目標を作る softmax の温度。初期値、Issue #315
MAX_EVAL = 16  # 先読みをする合法手の数（事前確率の上位）。取る手は別に全部評価する。初期値、Issue #315。全手の先読みは 1 局が数時間かかったため、この近似にした
# 駒の種類（1〜14、Pawn=1 ... Dragon=14）ごとの駒割りの点。標準的な点。玉は 0（終局で扱う）。Issue #315
PIECE_POINTS = {1: 1.0, 2: 3.0, 3: 3.0, 4: 5.0, 5: 6.0, 6: 8.0, 7: 10.0, 8: 0.0, 9: 6.0, 10: 6.0, 11: 6.0, 12: 6.0, 13: 9.0, 14: 12.0}
# 持ち駒の種類（歩・香・桂・銀・金・角・飛）の点。盤上の同じ種類と同じ点。Issue #315
HAND_POINTS = [1.0, 3.0, 3.0, 5.0, 6.0, 8.0, 10.0]
BLACK = 1  # 局面ツールの先手の番号（勝者・敗者の値）
WHITE = 2  # 後手の番号


# {
#   "責務": {"material_balance": "局面の符号から先手の駒割り合計 − 後手の駒割り合計を求める"},
#   "処理": ["盤の符号 1〜14 は先手、15〜28 は後手として種類ごとの点を足す", "持ち駒は先手 7 種、後手 7 種を点に換えて足す"],
#   "引数": {"codes": "board_codes（盤 81 個と持ち駒 14 個）"},
#   "戻り値": {"balance": "先手から見た駒割りの差（点）"}
# }
def material_balance(codes: Sequence[int]) -> float:
    balance = 0.0
    for code in codes[:81]:
        if code == 0:
            continue
        if code <= 14:
            balance += PIECE_POINTS[code]
        else:
            balance -= PIECE_POINTS[code - 14]
    for index, count in enumerate(codes[81:88]):
        balance += HAND_POINTS[index] * count
    for index, count in enumerate(codes[88:95]):
        balance -= HAND_POINTS[index] * count
    return balance


# {
#   "責務": {"terminal_result": "1 手指した後の局面の終局から、指した側の結果（勝ち 1、負け -1、無し 0）を返す"},
#   "処理": ["勝者があれば、指した側と比べる", "敗者があれば、指した側が敗者でないかを見る", "終局が無ければ 0"],
#   "引数": {"info": "PositionTool の応答（指した後）", "mover": "指した側の番号（先手 1、後手 2）"},
#   "戻り値": {"result": "勝ち 1、負け -1、無し 0"}
# }
def terminal_result(info: Dict[str, Any], mover: int) -> int:
    winner = info.get("winner")
    loser = info.get("loser")
    if winner:
        return 1 if winner == mover else -1
    if loser:
        return -1 if loser == mover else 1
    return 0


# {
#   "責務": {"candidate_indices": "先読みをする合法手の位置を決める（取る手と、事前確率の上位 max_eval 手）"},
#   "処理": ["合法手の行き先に相手の駒があれば取る手とする", "事前確率の大きい順に max_eval 手を足す", "位置の集合を返す"],
#   "引数": {"info": "PositionTool の応答（盤 81 マスを含む）", "legal": "合法手の USI", "log_priors": "合法手の対数確率", "max_eval": "上位の手数"},
#   "戻り値": {"indices": "先読みをする合法手の位置の集合"}
# }
def candidate_indices(info: Dict[str, Any], legal: Sequence[str], log_priors: Sequence[float], max_eval: int) -> set:
    board = info["board"]
    captures = {i for i, usi in enumerate(legal) if board[destination_index(usi)] != 0}
    ranked = sorted(range(len(legal)), key=lambda i: -log_priors[i])
    return captures | set(ranked[:max_eval])


# {
#   "責務": {"destination_index": "USI の行き先を盤 81 マスの位置（局面ツールの並び）にする"},
#   "処理": ["行き先の筋（数字）と段（英字）から、段×9＋筋（0 始まり）の位置を求める"],
#   "引数": {"usi": "USI の着手（打つ手も含む）"},
#   "戻り値": {"index": "0〜80 の位置"}
# }
def destination_index(usi: str) -> int:
    file_number = int(usi[2])
    rank_number = ord(usi[3]) - ord("a") + 1
    return (rank_number - 1) * 9 + (file_number - 1)


# {
#   "責務": {"search_policy": "合法手を 1 手先読みし、駒割りと終局を使った目標の確率を作る"},
#   "処理": [
#     "指す前の駒割りを求める",
#     "各合法手を局面ツールで指し、指した後の駒割りの増減と終局の結果を調べて、元に戻す",
#     "log 確率 + BETA × 駒割りの増減 + MATE_BONUS × 終局の結果 を点にする",
#     "点を TAU で割って softmax し、目標の確率にする"
#   ],
#   "引数": {
#     "tool": "PositionTool（局面は info の局面）",
#     "info": "指す前の PositionTool の応答（合法手と手番を含む）",
#     "prior": "合法手の着手 ID と確率の辞書（方策の出力）"
#   },
#   "戻り値": {"probs": "info の合法手の順の確率の列（合計 1）"},
#   "エラー": {"ValueError": "合法手が無い"}
# }
def search_policy(tool: Any, info: Dict[str, Any], prior: Dict[int, float], max_eval: int = MAX_EVAL) -> List[float]:
    legal = list(info["legal"])
    if not legal:
        raise ValueError("合法手が無いため、目標を作れません")
    mover = BLACK if info["side"] == "black" else WHITE
    sign = 1.0 if mover == BLACK else -1.0
    base = material_balance(board_codes_of(info))
    log_priors = [math.log(max(prior[parse_move_id(usi)], 1e-12)) for usi in legal]
    evaluated = candidate_indices(info, legal, log_priors, max_eval)
    scores: List[float] = list(log_priors)
    for index in sorted(evaluated):
        child = tool.send("move " + legal[index])
        gain = sign * (material_balance(board_codes_of(child)) - base)
        result = terminal_result(child, mover)
        tool.send("undo")
        scores[index] = log_priors[index] + BETA * gain + MATE_BONUS * result
    top = max(scores)
    weights = [math.exp((s - top) / TAU) for s in scores]
    total = sum(weights)
    return [w / total for w in weights]


# {
#   "責務": {"pick_index": "合法手の確率から、乱数で 1 手の位置を選ぶ"},
#   "処理": ["確率の列の累積で乱数から 1 手選ぶ"],
#   "引数": {"probs": "確率の列", "draw": "0 以上 1 未満の乱数"},
#   "戻り値": {"index": "選んだ合法手の位置"}
# }
def pick_index(probs: Sequence[float], draw: float) -> int:
    acc = 0.0
    for index, p in enumerate(probs):
        acc += p
        if draw < acc:
            return index
    return len(probs) - 1

