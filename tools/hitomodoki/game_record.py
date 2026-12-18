"""対局記録の検証と、系列モデルへ渡す位置ごとの特徴量（Issue #315 の sequence schema）。

対局記録（辞書）:
  game_id, moves（USI）, outcome（先手勝ち 1・引き分け 0・後手勝ち -1）, start_side,
  participants（black・white の AI ID）, boards（各局面の公開盤面、手数+1 個）,
  clock_ms（各手の消費時間、手数個）, eval_cp（各局面の評価、手数+1 個。自分の探索で得た値だけ）,
  private（手番ごとの非公開情報。特徴量には入れない）。
"""

from __future__ import annotations

import math
from typing import Any, Dict, List, Optional, Sequence

import numpy as np

from .usi_tokens import START_ID, parse_move_id

CLOCK_BUCKETS = 16
EVAL_BUCKETS = 16
EVAL_RANGE_CP = 800  # 評価の表示範囲（±800 cp を 16 段に分ける）。初期値、Issue #315
SIDES = ("black", "white")
OUTCOMES = (1, 0, -1)
PIECE_CODES = 29  # 空と、先後 14 種ずつの駒（符号 0〜28）
HAND_TYPES = 7  # 持ち駒の種類（歩・香・桂・銀・金・角・飛）
BOARD_CODE_LEN = 81 + 2 * HAND_TYPES  # 盤 81 マスの符号と、先後の持ち駒の数
HAND_SCALE = 18.0  # 持ち駒の数を割る値（歩の上限 18 枚）。初期値、Issue #315
BOARD_FEATURE_DIM = 81 * PIECE_CODES + 2 * HAND_TYPES


# {
#   "責務": {"board_features": "盤の符号（81 マス＋持ち駒）を one-hot と正規化した持ち駒の特徴量にする"},
#   "処理": ["マスごとに符号を one-hot にする", "持ち駒の数を HAND_SCALE で割って後ろに並べる"],
#   "引数": {"codes": "BOARD_CODE_LEN 個の整数（盤 81 マス、先の持ち駒 7、後の持ち駒 7）"},
#   "戻り値": {"features": "(BOARD_FEATURE_DIM,) の float32 配列"},
#   "エラー": {"ValueError": "個数が違う、または符号が範囲外"}
# }
def board_features(codes: Sequence[int]) -> np.ndarray:
    if len(codes) != BOARD_CODE_LEN:
        raise ValueError(f"盤の符号は {BOARD_CODE_LEN} 個必要です: {len(codes)}")
    squares = np.asarray(codes[:81], dtype=np.int64)
    if squares.min() < 0 or squares.max() >= PIECE_CODES:
        raise ValueError("盤の符号が範囲外です")
    out = np.zeros(BOARD_FEATURE_DIM, dtype=np.float32)
    out[np.arange(81) * PIECE_CODES + squares] = 1.0
    out[81 * PIECE_CODES:] = np.asarray(codes[81:], dtype=np.float32) / HAND_SCALE
    return out


# {
#   "責務": {"validate_record": "対局記録を検査し、既定値を補って返す"},
#   "処理": ["必須項目と手番・結果の値を検べる", "boards・eval_cp の長さが手数+1 か調べる", "clock_ms の長さが手数か調べる", "着手文字列を検べる"],
#   "引数": {"record": "対局記録の辞書", "board_dim": "boards の 1 局面の次元"},
#   "戻り値": {"record": "検査し既定値を補った辞書"},
#   "エラー": {"ValueError": "項目の欠落・長さ・値の不備"}
# }
def validate_record(record: Dict[str, Any], board_dim: int) -> Dict[str, Any]:
    if "board_codes" in record:
        record = dict(record)
        record["boards"] = [board_features(c) for c in record["board_codes"]]
        board_dim = BOARD_FEATURE_DIM
    for key in ("game_id", "moves", "outcome", "participants", "boards"):
        if key not in record:
            raise ValueError(f"対局記録に {key} がありません")
    moves = list(record["moves"])
    n = len(moves)
    start_side = record.get("start_side", "black")
    if start_side not in SIDES:
        raise ValueError(f"start_side は {SIDES} のどれかです: {start_side}")
    if record["outcome"] not in OUTCOMES:
        raise ValueError(f"outcome は {OUTCOMES} のどれかです: {record['outcome']}")
    boards = record["boards"]
    if len(boards) != n + 1:
        raise ValueError(f"boards は手数+1 個必要です: {len(boards)} != {n + 1}")
    for board in boards:
        if len(board) != board_dim:
            raise ValueError(f"盤面の次元が {board_dim} ではありません")
    clock = list(record.get("clock_ms", [0] * n))
    if len(clock) != n:
        raise ValueError("clock_ms は手数個必要です")
    evals = list(record.get("eval_cp", [None] * (n + 1)))
    if len(evals) != n + 1:
        raise ValueError("eval_cp は手数+1 個必要です")
    for usi in moves:
        parse_move_id(usi)
    participants = record["participants"]
    if "black" not in participants or "white" not in participants:
        raise ValueError("participants には black と white が必要です")
    return {
        "game_id": str(record["game_id"]),
        "moves": moves,
        "outcome": int(record["outcome"]),
        "start_side": start_side,
        "participants": dict(participants),
        "boards": [np.asarray(b, dtype=np.float32) for b in boards],
        "clock_ms": [int(c) for c in clock],
        "eval_cp": evals,
        "private": record.get("private", {}),
        **({"legal": _checked_legal(record["legal"], n)} if "legal" in record else {}),
        **({"policy_soft": _checked_soft(record["policy_soft"], record["legal"], n)} if "policy_soft" in record else {}),
    }


# {
#   "責務": {"_checked_legal": "局面ごとの合法手（着手 ID の列）を確かめて整える"},
#   "処理": ["手数+1 個あるかを確かめる", "各局面の合法手を int の列にする"],
#   "引数": {"legal": "局面 0〜n の合法手（USI の列）", "n": "手数"},
#   "戻り値": {"legal": "局面ごとの着手 ID の列"},
#   "エラー": {"ValueError": "局面の数が手数+1 でない"}
# }
def _checked_soft(soft: Sequence[Sequence[float]], legal: Sequence[Sequence[str]], n: int) -> List[List[float]]:
    # {"責務": {"_checked_soft": "局面ごとの方策の目標（合法手の順の確率）を確かめて整える"}, "処理": ["手数+1 個あるか確かめる", "各局面で合法手と同じ個数か確かめる（最後の局面は空でよい）", "確率の列にする"], "引数": {"soft": "局面ごとの確率の列", "legal": "局面ごとの合法手", "n": "手数"}, "戻り値": {"soft": "確率の列"}, "エラー": {"ValueError": "個数が合わない"}}
    if len(soft) != n + 1:
        raise ValueError(f"policy_soft は手数+1 個必要です: {len(soft)} != {n + 1}")
    out: List[List[float]] = []
    for i, row in enumerate(soft):
        if len(row) not in (0, len(legal[i])):
            raise ValueError(f"局面 {i} の方策の目標が合法手の数と合いません")
        out.append([float(x) for x in row])
    return out


def _checked_legal(legal: Sequence[Sequence[str]], n: int) -> List[List[int]]:
    if len(legal) != n + 1:
        raise ValueError(f"legal は手数+1 個必要です: {len(legal)} != {n + 1}")
    return [[parse_move_id(u) for u in row] for row in legal]


# {
#   "責務": {"side_to_move": "局面 i（i 手指した後）の手番を返す"},
#   "処理": ["開始の手番から i 回入れ替える"],
#   "引数": {"start_side": "開始の手番（black / white）", "ply": "指した手数 i"},
#   "戻り値": {"side": "black か white"}
# }
def side_to_move(start_side: str, ply: int) -> str:
    if ply % 2 == 0:
        return start_side
    return "white" if start_side == "black" else "black"


# {
#   "責務": {"clock_bucket": "1 手の消費時間（ミリ秒）を 0〜15 の段にする"},
#   "処理": ["log2(1 + ms/100) を切り捨て、15 で止める"],
#   "引数": {"ms": "消費時間（ミリ秒）"},
#   "戻り値": {"bucket": "0〜15"}
# }
def clock_bucket(ms: int) -> int:
    if ms <= 0:
        return 0
    return min(CLOCK_BUCKETS - 1, int(math.log2(1 + ms / 100)))


# {
#   "責務": {"eval_bucket": "評価値（cp）を 0〜15 の段にする"},
#   "処理": ["±EVAL_RANGE_CP の範囲に収めて 16 段に分ける"],
#   "引数": {"cp": "評価値（先手から見た cp）"},
#   "戻り値": {"bucket": "0〜15"}
# }
def eval_bucket(cp: int) -> int:
    clamped = max(-EVAL_RANGE_CP, min(EVAL_RANGE_CP - 1, cp))
    return (clamped + EVAL_RANGE_CP) * EVAL_BUCKETS // (2 * EVAL_RANGE_CP)


# {
#   "責務": {"extra_dim": "連続特徴の次元を返す"},
#   "処理": ["盤面・手番 2・時間の段 16・評価の段 16・評価ありの印 1 を足す"],
#   "引数": {"board_dim": "盤面の次元"},
#   "戻り値": {"dim": "次元"}
# }
def extra_dim(board_dim: int) -> int:
    return board_dim + 2 + CLOCK_BUCKETS + EVAL_BUCKETS + 1


# {
#   "責務": {"extra_row": "1 局面ぶんの連続特徴を作る（学習と推論で同じ規則）"},
#   "処理": ["公開盤面を先頭に入れる", "手番を one-hot にする", "無効な種類（時間・評価を使わない条件、評価が無い局面）は 0 のままにする"],
#   "引数": {
#     "board": "公開盤面の列",
#     "side": "局面の手番（black / white）",
#     "clock_ms": "直前の手の消費時間。START 局面は None",
#     "eval_cp": "局面の評価（自分の探索で得た値）。無い時は None",
#     "use_clock": "時間の特徴を入れるか",
#     "use_trace": "評価の特徴を入れるか"
#   },
#   "戻り値": {"row": "(extra_dim,) の float 配列"}
# }
def extra_row(
    board: List[float],
    side: str,
    clock_ms: Optional[int],
    eval_cp: Optional[int],
    use_clock: bool,
    use_trace: bool,
) -> np.ndarray:
    board_dim = len(board)
    row = np.zeros(extra_dim(board_dim), dtype=np.float32)
    row[:board_dim] = board
    base = board_dim
    row[base + SIDES.index(side)] = 1.0
    base += 2
    if use_clock and clock_ms is not None:
        row[base + clock_bucket(clock_ms)] = 1.0
    base += CLOCK_BUCKETS
    if use_trace and eval_cp is not None:
        row[base + eval_bucket(int(eval_cp))] = 1.0
        row[base + EVAL_BUCKETS] = 1.0
    return row


# {
#   "責務": {"encode_positions": "対局記録を位置ごとのトークン列と教師にする"},
#   "処理": [
#     "先頭に START トークンを置き、各手をトークンにする",
#     "局面 i の特徴は公開盤面・手番・直前の手の時間・評価を並べ、無効な種類は 0 にする",
#     "局面 i の方策の教師は次に指された手、価値の教師は結果を手番から見た値にする",
#     "最後の局面の方策の教師は -1（無視）にする"
#   ],
#   "引数": {
#     "record": "validate_record 済みの対局記録",
#     "use_clock": "時間の特徴を入れるか",
#     "use_trace": "評価（自分の探索で得た値）を入れるか"
#   },
#   "戻り値": {"tokens": "(n+1,) の着手 ID", "extra": "(n+1, extra_dim) の特徴", "policy_target": "(n+1,) の次の着手 ID。無ければ -1", "value_target": "(n+1,) の -1〜1", "game_id": "対局 ID"}
# }
def encode_positions(record: Dict[str, Any], use_clock: bool, use_trace: bool) -> Dict[str, Any]:
    n = len(record["moves"])
    board_dim = len(record["boards"][0])
    dim = extra_dim(board_dim)
    tokens = np.full(n + 1, START_ID, dtype=np.int64)
    extra = np.zeros((n + 1, dim), dtype=np.float32)
    policy_target = np.full(n + 1, -1, dtype=np.int64)
    value_target = np.zeros(n + 1, dtype=np.float32)
    legal = record.get("legal")
    soft = record.get("policy_soft")
    legal_target = np.full(n + 1, -1, dtype=np.int64)
    for i in range(n + 1):
        if i >= 1:
            tokens[i] = parse_move_id(record["moves"][i - 1])
        if i < n:
            policy_target[i] = parse_move_id(record["moves"][i])
            if legal is not None:
                if int(policy_target[i]) not in legal[i]:
                    raise ValueError(f"局面 {i} の着手が合法手に無いため、教師を作れません")
                legal_target[i] = legal[i].index(int(policy_target[i]))
        side = side_to_move(record["start_side"], i)
        clock_ms = record["clock_ms"][i - 1] if i >= 1 else None
        extra[i] = extra_row(record["boards"][i], side, clock_ms, record["eval_cp"][i], use_clock, use_trace)
        value_target[i] = record["outcome"] * (1.0 if side == "black" else -1.0)
    out = {
        "tokens": tokens,
        "extra": extra,
        "policy_target": policy_target,
        "value_target": value_target,
        "game_id": record["game_id"],
    }
    if legal is not None:
        out["legal"] = [np.asarray(row, dtype=np.int64) for row in legal]
        out["legal_target"] = legal_target
        rows = []
        for i in range(n + 1):
            if soft is not None and len(soft[i]) == len(legal[i]) and len(legal[i]) > 0:
                rows.append(np.asarray(soft[i], dtype=np.float32))
            else:
                hot = np.zeros(len(legal[i]), dtype=np.float32)
                if legal_target[i] >= 0:
                    hot[legal_target[i]] = 1.0
                rows.append(hot)
        out["legal_soft"] = rows
    return out


# {
#   "責務": {"truncate_record": "局面 k から始まる対局記録を作る（先頭の手順を捨てる）"},
#   "処理": ["k 手目以降の着手・盤面・時間・評価を取る", "開始手番を k 手後の手番にする", "結果と参加者は変えない"],
#   "引数": {"record": "validate_record 済みの対局記録", "k": "捨てる手数（0 以上、手数以下）"},
#   "戻り値": {"record": "切り出した対局記録"},
#   "エラー": {"ValueError": "k が範囲外"}
# }
def truncate_record(record: Dict[str, Any], k: int) -> Dict[str, Any]:
    n = len(record["moves"])
    if not 0 <= k <= n:
        raise ValueError(f"切り出し位置 {k} が範囲外です（手数 {n}）")
    out = dict(record)
    out["moves"] = record["moves"][k:]
    out["boards"] = record["boards"][k:]
    out["clock_ms"] = record["clock_ms"][k:]
    out["eval_cp"] = record["eval_cp"][k:]
    if "legal" in record:
        out["legal"] = record["legal"][k:]
    if "policy_soft" in record:
        out["policy_soft"] = record["policy_soft"][k:]
    out["start_side"] = side_to_move(record["start_side"], k)
    out["private"] = {}
    return out


# {
#   "責務": {"observation": "viewer 本人から見える情報だけを返す"},
#   "処理": ["公開の盤面・着手・時間・評価を入れる", "viewer 自身の非公開情報だけを入れる", "相手の非公開情報は含めない"],
#   "引数": {"record": "validate_record 済みの対局記録", "viewer": "black か white"},
#   "戻り値": {"observation": "見てよい情報だけの辞書"},
#   "エラー": {"ValueError": "viewer が black・white 以外"}
# }
def observation(record: Dict[str, Any], viewer: str) -> Dict[str, Any]:
    if viewer not in SIDES:
        raise ValueError(f"viewer は {SIDES} のどれかです: {viewer}")
    return {
        "game_id": record["game_id"],
        "moves": list(record["moves"]),
        "boards": record["boards"],
        "clock_ms": record["clock_ms"],
        "eval_cp": record["eval_cp"],
        "start_side": record["start_side"],
        "own_private": record.get("private", {}).get(viewer, {}),
    }


# {
#   "責務": {"own_league_records": "自分の AI が参加した対局だけを残す"},
#   "処理": ["participants に self_id があるかを見る", "無い対局は捨てる（他 AI の棋譜は学習に使わない）", "participants が無い行は不備として例外にする"],
#   "引数": {"rows": "対局記録の列", "self_id": "自分の AI ID"},
#   "戻り値": {"rows": "自分の対局だけの列"},
#   "エラー": {"ValueError": "participants が無い行がある"}
# }
def own_league_records(rows: List[Dict[str, Any]], self_id: str) -> List[Dict[str, Any]]:
    kept = []
    for row in rows:
        participants = row.get("participants")
        if not participants:
            raise ValueError(f"participants が無い対局があります: {row.get('game_id')}")
        if self_id in (participants.get("black"), participants.get("white")):
            kept.append(row)
    return kept

