"""対局記録（usi_match の games.jsonl）を再生して、局面ごとの特徴量と結果の目標値を作る。

真昼のほうき星（#308）の学習入口。合法手の生成は行わず、記録された手（USI 表記）を盤に適用する。
標準ライブラリと numpy だけを使う。
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Iterable, Optional

import numpy as np

# 盤の段（a が 1 段目）と筋（1〜9）の対応。USI の 1 文字目が筋、2 文字目が段。
RANK_LETTERS = "abcdefghi"
# 駒の基本種類（成り駒は基本種類に含めて数え、成りの数を別に数える）
BASE_TYPES = ("P", "L", "N", "S", "G", "B", "R")
# 成れない種類（K は手持ちにならず、G も成らない）
PROMOTABLE = ("P", "L", "N", "S", "B", "R")
# 平手初形の盤面（SFEN の盤面部分。1 段目から 9 段目の順）
STARTPOS_BOARD = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL"
# 結果の文字列から勝者（"black"・"white"・None）への対応
RESULT_OUTCOMES = {"a_win": "a", "b_win": "b", "draw": None}
# 盤の手番側の名前（先手 black、後手 white）
BLACK = "black"
WHITE = "white"
# 特徴量の次元: 自分・相手それぞれ（基本種類の盤上数 7、手持ち数 7、成り駒数 1）と、手数、駒得、玉安全、定数項
SIDE_FEATURES = len(BASE_TYPES) * 2 + 1
FEATURE_DIM = SIDE_FEATURES * 2 + 4
# 手数を正規化する分母（学習で手数の影響を小さくするための定数）
PLY_SCALE = 200.0
# 特徴量の版（駒得と玉安全を入れた版）。モデルの版の名前に含め、旧版（32 次元）と区別する（#308）
FEATURE_SCHEMA = "features-v2-material-king"
# 駒得を正規化する分母（駒の価値 100 を歩 1 枚とし、1000 で割る）
MATERIAL_SCALE = 1000.0
# 玉安全を正規化する分母（玉の隣接 8 マスの味方 1 枚を 1 とする点数を、30 点で割る）
KING_GUARD_POINTS = 30
# 駒の価値（歩 100・香 300・桂 400・銀 500・金 600・角 800・飛 1000）。成駒は alpha_beta の値（と・成香・成桂・成銀 600、馬 1000、龍 1200）
PIECE_VALUES = {"P": 100, "L": 300, "N": 400, "S": 500, "G": 600, "B": 800, "R": 1000}
PROMOTED_VALUES = {"P": 600, "L": 600, "N": 600, "S": 600, "B": 1000, "R": 1200}


class ReplayError(ValueError):
    """対局記録や USI の手が再生できない時に送出される例外。"""


# {
#   "責務": {"Board": "将棋の盤面と手持ちを保持し、USI の手を適用する"},
#   "処理": ["SFEN の盤面部分から駒を置く", "手を適用して駒を動かす・取る・打つ", "成りと手持ちを更新する"],
#   "フィールド": {"squares": "(筋, 段) から (手番側, 駒種, 成り) への辞書", "hands": "先手・後手の手持ち（基本種類の数）"},
#   "副作用": "apply_move は盤面と手持ちを変える",
#   "エラー": {"ReplayError": "形式が不正、または空の升から動かす時に送出される"}
# }
@dataclass
class Board:
    squares: dict[tuple[int, int], tuple[str, str, bool]] = field(default_factory=dict)
    hands: dict[str, dict[str, int]] = field(
        default_factory=lambda: {BLACK: {t: 0 for t in BASE_TYPES}, WHITE: {t: 0 for t in BASE_TYPES}}
    )

    # {
    #   "責務": {"from_sfen_board": "SFEN の盤面部分から盤を作る"},
    #   "処理": ["段ごとに駒と空升の数字を読む", "大文字を先手（black）、小文字を後手（white）とする", "+ が付いた駒を成り駒とする"],
    #   "引数": {"text": "SFEN の盤面部分（1 段目から 9 段目、/ 区切り）"},
    #   "戻り値": {"board": "作った盤面"},
    #   "エラー": {"ReplayError": "段数や駒の文字が不正な時に送出される"}
    # }
    @classmethod
    def from_sfen_board(cls, text: str) -> "Board":
        ranks = text.split("/")
        if len(ranks) != 9:
            raise ReplayError("盤面は 9 段である必要があります")
        board = cls()
        for rank_idx, row in enumerate(ranks):
            file_no = 9
            promoted = False
            for ch in row:
                if ch.isdigit():
                    file_no -= int(ch)
                    continue
                if ch == "+":
                    promoted = True
                    continue
                side = BLACK if ch.isupper() else WHITE
                base = ch.upper()
                if base not in BASE_TYPES and base != "K":
                    raise ReplayError(f"未知の駒です: {ch}")
                if file_no < 1:
                    raise ReplayError("1 段の升が多すぎます")
                board.squares[(file_no, rank_idx + 1)] = (side, base, promoted)
                file_no -= 1
                promoted = False
        return board

    # {
    #   "責務": {"apply_move": "USI の 1 手を盤と手持ちへ適用する"},
    #   "処理": ["打つ手なら手持ちから減らして升へ置く", "動かす手なら元の升の駒を取り、成りを反映して移す", "取った駒は手番側の手持ちへ成りを外して加える"],
    #   "引数": {"move": "USI の指し手（例 7g7f、P*5g、8h2b+）", "mover": "手番側（black または white）"},
    #   "戻り値": {"captured": "取った駒の基本種類（なければ None）"},
    #   "副作用": "盤面と手持ちを変える",
    #   "エラー": {"ReplayError": "手の形式が不正、または動かす駒が無い時に送出される"}
    # }
    def apply_move(self, move: str, mover: str) -> Optional[str]:
        if len(move) >= 4 and move[1] == "*":
            base = move[0].upper()
            if base not in BASE_TYPES:
                raise ReplayError(f"打てない駒です: {move}")
            to_sq = _parse_square(move[2:4])
            if self.hands[mover][base] <= 0:
                raise ReplayError(f"手持ちに無い駒を打ちました: {move}")
            if to_sq in self.squares:
                raise ReplayError(f"駒のある升へ打ちました: {move}")
            self.hands[mover][base] -= 1
            self.squares[to_sq] = (mover, base, False)
            return None
        if len(move) not in (4, 5):
            raise ReplayError(f"指し手の形式が不正です: {move}")
        from_sq = _parse_square(move[0:2])
        to_sq = _parse_square(move[2:4])
        promote = len(move) == 5 and move[4] == "+"
        if from_sq not in self.squares:
            raise ReplayError(f"空の升から動かしました: {move}")
        side, base, was_promoted = self.squares.pop(from_sq)
        if side != mover:
            raise ReplayError(f"相手の駒を動かしました: {move}")
        captured = None
        if to_sq in self.squares:
            _, captured_base, _ = self.squares[to_sq]
            captured = captured_base
            self.hands[mover][captured_base] += 1
        now_promoted = was_promoted or (promote and base in PROMOTABLE)
        self.squares[to_sq] = (mover, base, now_promoted)
        return captured


# {
#   "責務": {"_parse_square": "USI の升表記（例 7g）を (筋, 段) へ変換する"},
#   "処理": ["筋の数字を 1〜9 として読む", "段の英字を a〜i から 1〜9 へ変換する"],
#   "引数": {"text": "2 文字の升表記"},
#   "戻り値": {"square": "(筋, 段) の組"},
#   "エラー": {"ReplayError": "升の表記が不正な時に送出される"}
# }
def _parse_square(text: str) -> tuple[int, int]:
    if len(text) != 2 or not text[0].isdigit() or text[1] not in RANK_LETTERS:
        raise ReplayError(f"升の表記が不正です: {text}")
    file_no = int(text[0])
    if not 1 <= file_no <= 9:
        raise ReplayError(f"筋が範囲外です: {text}")
    return file_no, RANK_LETTERS.index(text[1]) + 1


# {
#   "責務": {"state_features": "盤面を手番側の視点の特徴量ベクトルにする"},
#   "処理": ["手番側と相手側の基本種類の盤上数・手持ち数・成り駒数を数える", "手数を PLY_SCALE で割って加える", "駒得（手番側から相手側を引く）を MATERIAL_SCALE で割って加える", "玉安全の差を KING_GUARD_POINTS で割って加える", "定数項 1 を加える"],
#   "引数": {"board": "盤面", "side_to_move": "手番側（black または white）", "ply": "開始局面からの手数"},
#   "戻り値": {"features": "長さ FEATURE_DIM の numpy 配列"},
#   "補足": ["値は手番側から見た値である（学習の目標値も同じ視点）"]
# }
def state_features(board: Board, side_to_move: str, ply: int) -> np.ndarray:
    opp_side = WHITE if side_to_move == BLACK else BLACK
    own = _side_counts(board, side_to_move)
    opp = _side_counts(board, opp_side)
    material_diff = _material(board, side_to_move) - _material(board, opp_side)
    king_diff = _king_guards(board, side_to_move) - _king_guards(board, opp_side)
    values = own + opp + [ply / PLY_SCALE, material_diff / MATERIAL_SCALE, king_diff / KING_GUARD_POINTS, 1.0]
    return np.asarray(values, dtype=np.float64)


# {
#   "責務": {"_material": "一方の側の駒の価値の合計（盤上と持ち駒）を返す"},
#   "処理": ["盤上の駒（玉を除く）を、成りの有無に応じた価値で足す", "持ち駒を基本種類の価値で足す"],
#   "引数": {"board": "盤面", "side": "数える側（black または white）"},
#   "戻り値": {"value": "駒の価値の合計（整数）"},
#   "補足": ["C++ の MaterialEvaluator（alpha_beta）と同じ値にする（fixture で一致を確かめる）"]
# }
def _material(board: Board, side: str) -> int:
    total = 0
    for sq_side, base, is_promoted in board.squares.values():
        if sq_side != side or base == "K":
            continue
        total += PROMOTED_VALUES[base] if is_promoted and base in PROMOTED_VALUES else PIECE_VALUES.get(base, 0)
    for base in BASE_TYPES:
        total += PIECE_VALUES[base] * board.hands[side][base]
    return total


# {
#   "責務": {"_king_guards": "一方の玉の隣接 8 マスにある味方の駒（玉以外）の数を、玉安全の点数（1 枚 30 点）で返す"},
#   "処理": ["盤上で玉を探す", "玉の隣接 8 マスのうち、同じ側の玉以外の駒の数を数える", "数に KING_GUARD_POINTS を掛ける"],
#   "引数": {"board": "盤面", "side": "玉の側（black または white）"},
#   "戻り値": {"points": "玉安全の点数（玉が盤上に無ければ 0）"},
#   "補足": ["C++ の KingSafetyEvaluator と同じ規則（持ち駒は数えない）"]
# }
def _king_guards(board: Board, side: str) -> int:
    king = None
    for (file_no, rank_no), (sq_side, base, _) in board.squares.items():
        if sq_side == side and base == "K":
            king = (file_no, rank_no)
            break
    if king is None:
        return 0
    guards = 0
    for df in (-1, 0, 1):
        for dr in (-1, 0, 1):
            if df == 0 and dr == 0:
                continue
            key = (king[0] + df, king[1] + dr)
            piece = board.squares.get(key)
            if piece is not None and piece[0] == side and piece[1] != "K":
                guards += 1
    return guards * KING_GUARD_POINTS


# {
#   "責務": {"_side_counts": "一方の側の駒数（盤上・手持ち・成り駒）を並べる"},
#   "処理": ["基本種類ごとに盤上の駒数を数える", "手持ちの数を続ける", "成り駒の数を最後に加える"],
#   "引数": {"board": "盤面", "side": "数える側（black または white）"},
#   "戻り値": {"counts": "SIDE_FEATURES 個の整数のリスト"}
# }
def _side_counts(board: Board, side: str) -> list[float]:
    on_board = {t: 0 for t in BASE_TYPES}
    promoted = 0
    for sq_side, base, is_promoted in board.squares.values():
        if sq_side != side:
            continue
        if base in on_board:
            on_board[base] += 1
        if is_promoted:
            promoted += 1
    counts = [float(on_board[t]) for t in BASE_TYPES]
    counts += [float(board.hands[side][t]) for t in BASE_TYPES]
    counts.append(float(promoted))
    return counts


# {
#   "責務": {"outcome_for_side": "対局結果を、ある側から見た目標値（勝ち 1、引き分け 0、負け -1）にする"},
#   "処理": ["結果の勝者を求める", "勝者が side なら 1、引き分けなら 0、それ以外は -1 を返す"],
#   "引数": {"winner": "勝者（black・white・None）", "side": "視点の側（black または white）"},
#   "戻り値": {"target": "-1.0、0.0、1.0 のいずれか"}
# }
def outcome_for_side(winner: Optional[str], side: str) -> float:
    if winner is None:
        return 0.0
    return 1.0 if winner == side else -1.0


# {
#   "責務": {"replay_game": "1 局の記録を再生し、開始局面の後の各局面の特徴量と目標値を返す"},
#   "処理": ["moves を順に盤へ適用する（moves は開始局面からの全手）", "opening_moves の後の局面から最後の局面まで、特徴量と手番側視点の目標値を作る", "勝者を結果の文字列から求める（a_is_black で先後を対応させる）"],
#   "引数": {"record": "usi_match の 1 局分の記録（result・a_is_black・opening_moves・moves を含む）"},
#   "戻り値": {"features": "局面ごとの特徴量の行列", "targets": "局面ごとの手番側視点の目標値", "game_id": "局の番号"},
#   "エラー": {"ReplayError": "記録が再生できない時に送出される"}
# }
def replay_game(record: dict[str, Any]) -> dict[str, Any]:
    result = record.get("result")
    if result not in RESULT_OUTCOMES:
        raise ReplayError(f"未知の結果です: {result}")
    # 先手・後手の割り当て（a_is_black が真なら engine a が先手）
    a_black = bool(record["a_is_black"])
    engine_side = {"a": BLACK if a_black else WHITE, "b": WHITE if a_black else BLACK}
    winner_engine = RESULT_OUTCOMES[result]
    winner = None if winner_engine is None else engine_side[winner_engine]
    black_side, white_side = BLACK, WHITE
    board = Board.from_sfen_board(STARTPOS_BOARD)
    # moves は開始局面からの全手（先頭が opening_moves と一致する）。局面の目標値は opening_moves の後から作る。
    sequence = list(record.get("moves", []))
    opening = list(record.get("opening_moves", []))
    if sequence[: len(opening)] != opening:
        raise ReplayError("moves の先頭が opening_moves と一致しません")
    start = len(opening)
    feats: list[np.ndarray] = []
    targets: list[float] = []
    for ply in range(len(sequence) + 1):
        if ply >= start:
            side_to_move = black_side if ply % 2 == 0 else white_side
            feats.append(state_features(board, side_to_move, ply))
            targets.append(outcome_for_side(winner, side_to_move))
        if ply == len(sequence):
            break
        mover = black_side if ply % 2 == 0 else white_side
        if sequence[ply] in ("resign", "win", "none"):
            raise ReplayError(f"指し手として扱えない値です: {sequence[ply]}")
        board.apply_move(sequence[ply], mover)
    matrix = np.vstack(feats) if feats else np.zeros((0, FEATURE_DIM))
    return {"features": matrix, "targets": np.asarray(targets, dtype=np.float64), "game_id": int(record["game"])}


# {
#   "責務": {"load_games": "usi_match の games.jsonl を読んで、局ごとの記録の列にする"},
#   "処理": ["1 行ずつ JSON として読む", "空行を飛ばす"],
#   "引数": {"path": "games.jsonl のパス"},
#   "戻り値": {"records": "局ごとの記録の列"},
#   "エラー": {"ReplayError": "JSON が読めない行がある時に送出される"}
# }
def load_games(path: Path) -> list[dict[str, Any]]:
    records: list[dict[str, Any]] = []
    with Path(path).open(encoding="utf-8") as fp:
        for line_no, line in enumerate(fp, start=1):
            if not line.strip():
                continue
            try:
                records.append(json.loads(line))
            except json.JSONDecodeError as exc:
                raise ReplayError(f"{line_no} 行目の JSON が読めません") from exc
    return records


# {
#   "責務": {"featurize": "局の記録の列を、局ごとの再生結果（特徴量と目標値）の列にする"},
#   "処理": ["各局を replay_game で再生する", "再生できない局があれば例外をそのまま送出する"],
#   "引数": {"records": "局の記録の列"},
#   "戻り値": {"games": "局ごとの再生結果の列"},
#   "エラー": {"ReplayError": "局が再生できない時に送出される"}
# }
def featurize(records: Iterable[dict[str, Any]]) -> list[dict[str, Any]]:
    return [replay_game(r) for r in records]


# {
#   "責務": {"split_indices": "局の番号を seed で並べ替え、train・valid・test の局番号の配列に分ける"},
#   "処理": ["seed から乱数で順番を決める", "先頭から train・valid の割合で切る", "残りを test にする（割合の和が 1 なら test は空）"],
#   "引数": {"count": "局の数", "seed": "分割の乱数種", "fractions": "(train, valid) の割合"},
#   "戻り値": {"groups": "組名から局番号の配列への辞書"},
#   "エラー": {"ReplayError": "割合が不正、または局が 0 件の時に送出される"}
# }
def split_indices(count: int, seed: int, fractions: tuple[float, float] = (0.7, 0.15)) -> dict[str, np.ndarray]:
    train_frac, valid_frac = fractions
    if not (0.0 < train_frac and 0.0 < valid_frac and train_frac + valid_frac <= 1.0):
        raise ReplayError("分割の割合が不正です")
    if count < 1:
        raise ReplayError("局がありません")
    order = np.random.default_rng(seed).permutation(count)
    n_train = max(1, int(round(count * train_frac)))
    n_valid = max(1, int(round(count * valid_frac)))
    n_valid = min(n_valid, count - n_train)
    return {
        "train": order[:n_train],
        "valid": order[n_train:n_train + n_valid],
        "test": order[n_train + n_valid:],
    }


# {
#   "責務": {"stack": "局の再生結果から、指定の局番号だけを 1 組の配列にまとめる"},
#   "処理": ["指定の局の特徴量を縦に積む", "目標値と局番号も同じ順で連結する", "局が無ければ空の配列を返す"],
#   "引数": {"games": "局ごとの再生結果の列", "indices": "使う局の番号の配列"},
#   "戻り値": {"stacked": "(特徴量行列, 目標値の配列, 局番号の配列)"}
# }
def stack(games: list[dict[str, Any]], indices: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    chosen = [games[int(i)] for i in indices]
    if not chosen:
        return np.zeros((0, FEATURE_DIM)), np.zeros(0), np.zeros(0, dtype=np.int64)
    feats = np.vstack([g["features"] for g in chosen])
    targets = np.concatenate([g["targets"] for g in chosen])
    ids = np.concatenate([np.full(len(g["targets"]), g["game_id"], dtype=np.int64) for g in chosen])
    return feats, targets, ids


# {
#   "責務": {"build_dataset": "局の記録の列から、局単位で分けた学習・検証・評価用の特徴量と目標値を作る"},
#   "処理": ["各局を再生する", "split_indices で局を分ける", "各組を stack でまとめる"],
#   "引数": {"records": "局の記録の列", "seed": "分割の乱数種", "fractions": "(train, valid) の割合。残りは test"},
#   "戻り値": {"splits": "組名（train・valid・test）から (特徴量行列, 目標値の配列, 局番号の配列) への辞書"},
#   "エラー": {"ReplayError": "局が再生できない時、または割合が不正な時に送出される"}
# }
def build_dataset(records: Iterable[dict[str, Any]], seed: int, fractions: tuple[float, float] = (0.7, 0.15)) -> dict[str, tuple[np.ndarray, np.ndarray, np.ndarray]]:
    games = featurize(records)
    groups = split_indices(len(games), seed, fractions)
    return {name: stack(games, idx) for name, idx in groups.items()}
