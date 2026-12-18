#!/usr/bin/env python3
"""おばけ かどか の Player 本体。盤面を素朴に見て「この駒を、ここ」と候補を作り、拒否と成功から一局限定の経験を覚える。

合法手一覧は入力にせず、Core の判定は呼び出し側（Runtime）が行う。本モジュールは拒否結果を report で受け取り、同一手番で刺し直す。
"""

from __future__ import annotations

import random
import re
from dataclasses import asdict, dataclass

# かどかの版。版の付け方は #216 の設計で未定義のため、仮の値（#216）。
KADOKA_VERSION = "0.2.0"  # 仮の値（#216）
# 盤の筋・段の数（将棋盤の大きさ。盤の事実）。
BOARD_SIZE = 9
# 段の記号（a が 1 段目）。
RANK_LETTERS = "abcdefghi"
# 飛び駒の最大距離（盤の大きさから決まる）。遮蔽物は見ないため、盤の端まで届く。
SLIDE_MAX = BOARD_SIZE - 1
# 候補の雑音の重み。仮の値（#216: 数値は実測後に決める）。
NOISE_WEIGHT = 0.3  # 仮の値（#216: 実測後に決める）
# 中央寄りを少し好む重み。仮の値（#216: 数値は実測後に決める）。
PREFERENCE_WEIGHT = 0.01  # 仮の値（#216: 実測後に決める）
# 取れると見えた候補へ足す加点。仮の値（#216: 数値は実測後に決める）。
CAPTURE_BONUS = 1.0  # 仮の値（#216: 実測後に決める）
# 「沢山動く」と見なす粗い移動先数の下限。仮の値（#216: 数値は実測後に決める）。
MANY_PLACES_THRESHOLD = 5  # 仮の値（#216: 実測後に決める）
# 「沢山動く」駒の候補へ足す加点。仮の値（#216: 数値は実測後に決める）。
MANY_PLACES_BONUS = 0.2  # 仮の値（#216: 実測後に決める）
# 成功した見立て 1 回あたりの加点。仮の値（#216: 数値は実測後に決める）。
ADVANCE_WEIGHT = 0.05  # 仮の値（#216: 前へ出たい小さな好み。実測後に決める）

KING_NEAR_WEIGHT = 0.15  # 仮の値（#216: 相手の玉へ近づきたい小さな好み。league 測定で決めた暫定）

DROP_PENALTY = 0.3  # 仮の値（#216: 打ちを選びにくくする小さな好み。実測後に決める）

BLOCKER_AWARENESS = 0.85  # 仮の値（#216: 飛び駒が途中の駒を見落とさない確率。実測後に決める）

# 取れる駒の粗い大きさ（取るなら大きい方が嬉しい、という素朴な見え方）。
CAPTURE_SIZE = {"pawn": 1, "lance": 2, "knight": 2, "silver": 3, "gold": 3, "bishop": 5, "rook": 5, "king": 1}

KING_REACH_BONUS = 0.8  # 仮の値（#216: 動いた先から相手の玉に届きそうに見える時の小さな好み。league 測定で決めた暫定）

DANGER_WEIGHT = 0.5  # 仮の値（#216: 相手の駒に取られそうに見える先を避ける小さな好み。駒の大きさに掛ける。league 測定で決めた暫定）

MEMORY_BONUS = 0.1  # 仮の値（#216: 受理された見立ての加点。大きいと同じ動きを繰り返し千日手・持将棋になるため小さくした。league 測定で決めた暫定）
# 拒否された見立て 1 回あたりの減点。仮の値（#216: 数値は実測後に決める）。
MEMORY_PENALTY = 1.0  # 仮の値（#216: 実測後に決める）
# 拒否済みの見立てを、減点を外して低確率で再探索する確率。仮の値（#216: 数値は実測後に決める）。
EXPLORE_RATE = 0.1  # 仮の値（#216: 実測後に決める）
# 1 手番で検討する候補数の上限（探索 budget）。仮の値（#216: 数値は実測後に決める）。
EXPLORATION_BUDGET = 60  # 仮の値（#216: league 測定で決めた暫定。実測後に見直す）
# 同一手番の再提出の上限。Runtime の max_engine_attempts_per_turn（既定 3）はかどかの対局では同じ値へ上げて使う。
RETRY_LIMIT = 200  # 仮の値（#216: Runtime の max_engine_attempts_per_turn と同じ値にして使う。実測後に決める）
# 無駄な推論（みかん等）の発生確率。仮の値（#216: 数値は実測後に決める）。
DISTRACTION_RATE = 0.1  # 仮の値（#216: 実測後に決める）
# 無駄な推論が 1 回に消費する検討 budget の上限。仮の値（#216: 数値は実測後に決める）。
MAX_BUDGET_IMPACT = 1  # 仮の値（#216: 実測後に決める）
# 無駄な推論の種類（reason code）。
DISTRACTION_EVENTS = ("mikan_found", "mikan_eat", "mikan_tasty")
# 対局結果の種類。
GAME_RESULTS = ("win", "lose")
# 盤面上の側。自分（self）と相手（enemy）。
SIDES = ("self", "enemy")
# 駒ごとの粗い移動。(筋の差, 段の差) の組。段の差は自分側から見て 1 が前進（盤では段の番号が減る）。
# 第 2 要素は、飛び駒（スライド）かどうか。
MOVE_TABLE = {
    "pawn": (((0, 1),), False),
    "lance": (((0, 1),), True),
    "knight": (((-1, 2), (1, 2)), False),
    "silver": (((0, 1), (-1, 1), (1, 1), (-1, -1), (1, -1)), False),
    "gold": (((0, 1), (-1, 1), (1, 1), (-1, 0), (1, 0), (0, -1)), False),
    "bishop": (((-1, -1), (1, -1), (-1, 1), (1, 1)), True),
    "rook": (((0, 1), (0, -1), (-1, 0), (1, 0)), True),
    "king": (((0, 1), (-1, 1), (1, 1), (-1, 0), (1, 0), (-1, -1), (1, -1), (0, -1)), False),
}
# 盤のマス名（例: 7g）の形。
SQUARE_PATTERN = re.compile(r"^([1-9])([a-i])$")
# 成れる駒の種類（成ると金と同じ動き、または馬・龍になる）。玉・金は成らない。
PROMOTABLE = frozenset({"pawn", "lance", "knight", "silver", "bishop", "rook"})
# 成ると金と同じ動きになる小駒の種類。
GOLD_LIKE = frozenset({"pawn", "lance", "knight", "silver"})
# 敵陣の最後の段（自分から見て 1〜3 段目）。成りを選べる範囲の境界。
ENEMY_ZONE_LAST_RANK = 3
# 打ちの候補キーに使う駒の記号（SFEN の記号と同じ）。
HAND_LETTERS = {"pawn": "P", "lance": "L", "knight": "N", "silver": "S", "gold": "G", "bishop": "B", "rook": "R"}


# {
#   "責務": {"KadokaError": "Kadoka の入力や呼び出し順の不備を、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"KadokaError": "盤面・設定・呼び出し順が不正なときに送出される"}
# }
class KadokaError(ValueError):
    pass


# {
#   "責務": {"KadokaConfig": "かどかの設定（seed・distraction・budget・presentation 等）を保持し、値を検査する"},
#   "処理": ["型と範囲を __post_init__ で検査する"],
#   "フィールド": {
#     "seed": "再現性のための seed（整数）",
#     "distraction_enabled": "無駄な推論を発生させるか",
#     "distraction_rate": "無駄な推論の発生確率（0 以上 1 以下）",
#     "max_budget_impact": "無駄な推論が 1 回に消費する検討 budget の上限（0 以上）",
#     "exploration_budget": "1 手番で検討する候補数の上限（1 以上）",
#     "presentation_enabled": "台詞・画像の表示を有効にするか。decision には影響させない",
#     "retry_limit": "同一手番の再提出の上限（1 以上）",
#     "blocker_awareness": "飛び駒が途中の駒を見落とさない確率（0 以上 1 以下。1 未満の分だけ遮蔽物を誤認する）"
#   },
#   "副作用": {},
#   "エラー": {"KadokaError": "型・範囲が不正なとき"}
# }
@dataclass
class KadokaConfig:
    seed: int
    distraction_enabled: bool = True
    distraction_rate: float = DISTRACTION_RATE
    max_budget_impact: int = MAX_BUDGET_IMPACT
    exploration_budget: int = EXPLORATION_BUDGET
    presentation_enabled: bool = False
    retry_limit: int = RETRY_LIMIT
    blocker_awareness: float = BLOCKER_AWARENESS

    # {
    #   "責務": {"__post_init__": "設定値の型と範囲を検査する"},
    #   "処理": ["seed を bool でない整数として検査する", "rate を 0 以上 1 以下の数として検査する", "budget・retry を範囲で検査する"],
    #   "副作用": {},
    #   "エラー": {"KadokaError": "いずれかの値が不正なとき"}
    # }
    def __post_init__(self) -> None:
        if not _is_int(self.seed):
            raise KadokaError(f"seed は整数で指定してください: {self.seed!r}")
        if not isinstance(self.distraction_rate, (int, float)) or isinstance(self.distraction_rate, bool):
            raise KadokaError("distraction_rate は数で指定してください")
        if not 0 <= self.distraction_rate <= 1:
            raise KadokaError(f"distraction_rate は 0 以上 1 以下で指定してください: {self.distraction_rate}")
        if not _is_int(self.max_budget_impact) or self.max_budget_impact < 0:
            raise KadokaError(f"max_budget_impact は 0 以上の整数で指定してください: {self.max_budget_impact!r}")
        if not _is_int(self.exploration_budget) or self.exploration_budget < 1:
            raise KadokaError(f"exploration_budget は 1 以上の整数で指定してください: {self.exploration_budget!r}")
        if not isinstance(self.blocker_awareness, (int, float)) or isinstance(self.blocker_awareness, bool) or not 0 <= self.blocker_awareness <= 1:
            raise KadokaError(f"blocker_awareness は 0 以上 1 以下の数で指定してください: {self.blocker_awareness!r}")
        if not _is_int(self.retry_limit) or self.retry_limit < 1:
            raise KadokaError(f"retry_limit は 1 以上の整数で指定してください: {self.retry_limit!r}")


# {
#   "責務": {"_is_int": "値が bool でない整数か判定する"},
#   "処理": ["int か判定し、bool は除外する"],
#   "引数": {"value": "判定する値"},
#   "戻り値": {"is_int": "bool でない整数なら True"}
# }
def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"parse_square": "マス名（例: 7g）を筋と段の番号に変換する"},
#   "処理": ["正規表現で形を検査する", "段の文字を 1 始まりの番号にする"],
#   "引数": {"name": "マス名"},
#   "戻り値": {"square": "(筋, 段) の組。筋は 1 から 9、段は 1 から 9"},
#   "エラー": {"KadokaError": "マス名の形が不正なとき"}
# }
def parse_square(name: str) -> tuple[int, int]:
    match = SQUARE_PATTERN.match(name) if isinstance(name, str) else None
    if match is None:
        raise KadokaError(f"マス名が不正です: {name!r}")
    return int(match.group(1)), RANK_LETTERS.index(match.group(2)) + 1


# {
#   "責務": {"square_name": "筋と段の番号からマス名を作る"},
#   "処理": ["段の番号を文字にする"],
#   "引数": {"file_no": "筋（1 から 9）", "rank_no": "段（1 から 9）"},
#   "戻り値": {"name": "マス名（例: 7g）"}
# }
def square_name(file_no: int, rank_no: int) -> str:
    return f"{file_no}{RANK_LETTERS[rank_no - 1]}"


# {
#   "責務": {"validate_board": "観測した盤面が、かどかの見る形（側と駒の種類）として正しいか検査する"},
#   "処理": ["盤が辞書か検査する", "各マス名・側・駒の種類を検査する"],
#   "引数": {"board": "マス名から {side, kind} への辞書"},
#   "戻り値": {"board": "検査を通った盤面（同じ辞書）"},
#   "エラー": {"KadokaError": "盤面の形、側、駒の種類が不正なとき"}
# }
def validate_board(board: object) -> dict:
    if not isinstance(board, dict):
        raise KadokaError("board は辞書で指定してください")
    for square, piece in board.items():
        parse_square(square)
        if not isinstance(piece, dict):
            raise KadokaError(f"駒は辞書で指定してください: {square}")
        if piece.get("side") not in SIDES:
            raise KadokaError(f"side は self か enemy で指定してください: {square}")
        if piece.get("kind") not in MOVE_TABLE:
            raise KadokaError(f"未知の駒の種類です: {square} {piece.get('kind')!r}")
        if "promoted" in piece:
            if not isinstance(piece["promoted"], bool):
                raise KadokaError(f"promoted は bool で指定してください: {square}")
            if piece["promoted"] and piece["kind"] not in PROMOTABLE:
                raise KadokaError(f"この駒は成れません: {square} {piece['kind']!r}")
    return board


# {
#   "責務": {"validate_hand": "持ち駒（自分・相手の駒の種類ごとの枚数）が正しいか検査する"},
#   "処理": ["辞書か検査する", "側が self・enemy だけか検査する", "駒の種類が玉以外の既知の種類か検査する", "枚数が 0 以上の整数か検査する"],
#   "引数": {"hand": "{side: {kind: count}} の辞書（未指定は空の持ち駒として扱う）"},
#   "戻り値": {"hand": "検査を通った持ち駒（同じ辞書。None のときは空の辞書）"},
#   "エラー": {"KadokaError": "持ち駒の形、側、駒の種類、枚数が不正なとき"},
#   "補足": "玉は持ち駒にならないため除く（SFEN の規則と同じ）"
# }
def validate_hand(hand: object) -> dict:
    if hand is None:
        return {}
    if not isinstance(hand, dict):
        raise KadokaError("hand は辞書で指定してください")
    for side, pieces in hand.items():
        if side not in SIDES:
            raise KadokaError(f"hand の側は self か enemy で指定してください: {side!r}")
        if not isinstance(pieces, dict):
            raise KadokaError(f"hand.{side} は辞書で指定してください")
        for kind, count in pieces.items():
            if kind not in MOVE_TABLE or kind == "king":
                raise KadokaError(f"持ち駒にできない駒の種類です: {kind!r}")
            if not _is_int(count) or count < 0:
                raise KadokaError(f"持ち駒の枚数は 0 以上の整数で指定してください: {kind!r}")
    return hand


# {
#   "責務": {"_steps": "駒の種類と成りの有無から、移動の一覧（列、行、飛べる距離）を返す"},
#   "処理": ["成った小駒（歩・香・桂・銀）は金と同じ動きにする", "成った角は角の斜めに加えて縦横一歩を足す", "成った飛車は飛車の縦横に加えて斜め一歩を足す"],
#   "引数": {"kind": "駒の種類", "promoted": "成っているなら True"},
#   "戻り値": {"steps": "(列の差, 行の差（前進が正）, 距離) の一覧"}
# }
def _steps(kind: str, promoted: bool) -> list[tuple[int, int, int]]:
    if promoted and kind in GOLD_LIKE:
        kind = "gold"
    moves, sliding = MOVE_TABLE[kind]
    steps = [(df, dr, SLIDE_MAX if sliding else 1) for df, dr in moves]
    if promoted and kind == "bishop":
        steps += [(0, 1, 1), (0, -1, 1), (1, 0, 1), (-1, 0, 1)]
    if promoted and kind == "rook":
        steps += [(1, 1, 1), (1, -1, 1), (-1, 1, 1), (-1, -1, 1)]
    return steps


# {
#   "責務": {"_promotion_options": "移動について、成りを選べるかの候補（成らない・成る）を返す"},
#   "処理": ["成れない駒、または既に成っている駒は成らない一通りだけ返す", "移動の元か先が敵陣（1〜3段目）なら成る候補も足す"],
#   "引数": {"piece": "自分の駒（kind と promoted を持つ）", "from_rank": "移動元の段", "to_rank": "移動先の段"},
#   "戻り値": {"options": "成るかどうか（False・True）の一覧"},
#   "補足": "強制成りや行き所の無い駒の判定は見ない（#216 の許容する誤認）"
# }
def _promotion_options(piece: dict, from_rank: int, to_rank: int) -> list[bool]:
    if piece["kind"] not in PROMOTABLE or piece.get("promoted", False):
        return [False]
    if min(from_rank, to_rank) <= ENEMY_ZONE_LAST_RANK:
        return [False, True]
    return [False]


# {
#   "責務": {"_reaches": "ある駒が、あるマスから目標のマスへ（途中の駒を見ずに）届きそうに見えるかを返す"},
#   "処理": ["駒の粗い移動の各方向を、届く歩数まで伸ばす", "目標に当たれば True を返す"],
#   "引数": {"kind": "駒の種類", "promoted": "成っているか", "origin": "(筋, 段) の位置", "goal": "(筋, 段) の目標", "forward_sign": "前進する段の向き（自分は -1、相手は +1）"},
#   "戻り値": {"reaches": "届きそうなら True"},
#   "補足": "遮蔽物は見ない粗い見え方（#216 の許容する誤認）"
# }
def _reaches(kind: str, promoted: bool, origin: tuple[int, int], goal: tuple[int, int], forward_sign: int) -> bool:
    for df, dr_forward, reach in _steps(kind, promoted):
        for step in range(1, reach + 1):
            if (origin[0] + df * step, origin[1] + forward_sign * dr_forward * step) == goal:
                return True
    return False


# {
#   "責務": {"perceive_candidates": "自分の駒の移動と持ち駒の打ちについて、粗い候補を作る（合法性は見ない）"},
#   "処理": ["自分の駒をマス名順に走査し、成りの有無で移動を当てる", "盤内で自駒以外への移動を候補にする（成る候補を含む）", "持ち駒ごとに空きマスへの打ちを候補にする", "取れる見えか（相手駒があるか）を付ける", "移動先数を駒・持ち駒ごとに数える"],
#   "引数": {"board": "検査済みの盤面", "hand": "検査済みの持ち駒（省略可）", "sees_blockers": "飛び駒の 1 方向ごとに、途中の駒を見るかを返す関数（マス名・筋の向き・段の向きを受ける）。省略時は遮蔽物を見ない"},
#   "戻り値": {"result": "candidates（候補の一覧）と mobility（マス名または hand:駒の種類から粗い移動先数への辞書）を持つ辞書"},
#   "副作用": {},
#   "補足": "遮蔽物を見ない方向では、飛び駒が他の駒を越えて候補を作る（#216 の許容する誤認）。見る方向では自駒の手前で止まり、相手駒を取る所で止まる。打ちは二歩・打ち歩詰めを見ない（#216）。候補には前進量 forward・敵玉との距離 king_gap・取る駒の大きさ capture_size を付ける"
# }
def perceive_candidates(board: dict, hand: dict | None = None, sees_blockers=None) -> dict:
    candidates: list[dict] = []
    mobility: dict[str, int] = {}
    enemy_king = next((parse_square(sq) for sq, pc in board.items() if pc["side"] == "enemy" and pc["kind"] == "king"), None)
    danger: set[tuple[int, int]] = set()
    for square, enemy_piece in board.items():
        if enemy_piece["side"] != "enemy":
            continue
        origin = parse_square(square)
        for df, dr_forward, reach in _steps(enemy_piece["kind"], enemy_piece.get("promoted", False)):
            for step in range(1, reach + 1):
                point = (origin[0] + df * step, origin[1] + dr_forward * step)
                if not (1 <= point[0] <= BOARD_SIZE and 1 <= point[1] <= BOARD_SIZE):
                    break
                danger.add(point)
                if square_name(*point) in board:
                    break
    for square in sorted(board):
        piece = board[square]
        if piece["side"] != "self":
            continue
        file_no, rank_no = parse_square(square)
        promoted = piece.get("promoted", False)
        count = 0
        for df, dr_forward, reach in _steps(piece["kind"], promoted):
            dr = -dr_forward
            sees = reach > 1 and sees_blockers is not None and sees_blockers(square, df, dr)
            for step in range(1, reach + 1):
                tf = file_no + df * step
                tr = rank_no + dr * step
                if not (1 <= tf <= BOARD_SIZE and 1 <= tr <= BOARD_SIZE):
                    break
                target_square = square_name(tf, tr)
                target = board.get(target_square)
                if target is not None and target["side"] == "self":
                    if sees:
                        break
                    continue
                for promote in _promotion_options(piece, rank_no, tr):
                    direction = f"{piece['kind']}:{_sign(df)},{_sign(dr)}"
                    if promote:
                        direction += ":promote"
                    candidates.append(
                        {
                            "from": square,
                            "to": target_square,
                            "key": f"{square}{target_square}" + ("+" if promote else ""),
                            "piece": piece["kind"],
                            "capture": target is not None,
                            "direction": direction,
                            "drop": False,
                            "promote": promote,
                            "forward": rank_no - tr,
                            "king_gap": None if enemy_king is None else max(abs(tf - enemy_king[0]), abs(tr - enemy_king[1])),
                            "capture_size": CAPTURE_SIZE.get(target["kind"], 1) if target is not None else 0,
                            "reach_king": enemy_king is not None and _reaches(piece["kind"], promoted or promote, (tf, tr), enemy_king, -1),
                            "danger_size": CAPTURE_SIZE.get(piece["kind"], 1) if (tf, tr) in danger else 0,
                        }
                    )
                    count += 1
                if sees and target is not None:
                    break
        mobility[square] = count
    empty = [square_name(f, r) for f in range(1, BOARD_SIZE + 1) for r in range(1, BOARD_SIZE + 1) if square_name(f, r) not in board]
    for kind, count in sorted((hand or {}).get("self", {}).items()):
        if count <= 0:
            continue
        source = f"hand:{kind}"
        mobility[source] = len(empty)
        for square in empty:
            candidates.append(
                {
                    "from": source,
                    "to": square,
                    "key": f"{HAND_LETTERS[kind]}*{square}",
                    "piece": kind,
                    "capture": False,
                    "direction": f"drop:{kind}",
                    "drop": True,
                    "promote": False,
                    "forward": 0,
                    "king_gap": None if enemy_king is None else max(abs(parse_square(square)[0] - enemy_king[0]), abs(parse_square(square)[1] - enemy_king[1])),
                    "capture_size": 0,
                    "reach_king": enemy_king is not None and _reaches(kind, False, parse_square(square), enemy_king, -1),
                    "danger_size": CAPTURE_SIZE.get(kind, 1) if parse_square(square) in danger else 0,
                }
            )
    return {"candidates": candidates, "mobility": mobility}


# {
#   "責務": {"_sign": "数の符号を -1、0、1 のいずれかで返す"},
#   "処理": ["正、負、零を判定する"],
#   "引数": {"value": "符号を取る整数"},
#   "戻り値": {"sign": "-1、0、1 のいずれか"}
# }
def _sign(value: int) -> int:
    return (value > 0) - (value < 0)


# {
#   "責務": {"EpisodeMemory": "一局の中だけの、拒否と成功から覚えた粗い見立てを保持する"},
#   "処理": ["見立て（駒の種類と向き）ごとに成功数と拒否数を数える", "候補の加点・減点を返す", "対局開始時に空へ戻す"],
#   "フィールド": {"_stats": "見立てキーから {success, reject} への辞書"},
#   "副作用": {"update": "見立ての数を変える", "reset": "全見立てを破棄する"},
#   "補足": "対局をまたいで持ち越さない。無関係な思考（distraction）は更新に渡さない"
# }
class EpisodeMemory:
    # {
    #   "責務": {"__init__": "空の見立て表を作る"},
    #   "処理": ["空の辞書を作る"],
    #   "副作用": {}
    # }
    def __init__(self) -> None:
        self._stats: dict[str, dict[str, int]] = {}

    # {
    #   "責務": {"reset": "全見立てを破棄し、空へ戻す（新規対局・終局で使う）"},
    #   "処理": ["辞書を空にする"],
    #   "副作用": {"_stats": "空になる"}
    # }
    def reset(self) -> None:
        self._stats = {}

    # {
    #   "責務": {"snapshot": "現在の見立て表の写しを返す（テストと記録用）"},
    #   "処理": ["各見立ての成功数と拒否数を複製する"],
    #   "戻り値": {"stats": "見立てキーから {success, reject} への辞書の写し"}
    # }
    def snapshot(self) -> dict[str, dict[str, int]]:
        return {key: dict(value) for key, value in self._stats.items()}

    # {
    #   "責務": {"adjustment": "見立ての加点・減点を、探索の乱数を使って決める"},
    #   "処理": ["見立てがなければ 0 を返す", "成功の加点を計算する", "拒否の減点を計算する", "拒否がある時、低確率で減点を外して再探索する"],
    #   "引数": {"key": "見立てキー（駒の種類と向き）", "explore_draw": "0 以上 1 未満の乱数（候補ごとに決めた値）"},
    #   "戻り値": {"result": "value（加減点）と hit（参照した見立ての記録。無ければ None）を持つ辞書"},
    #   "副作用": {}
    # }
    def adjustment(self, key: str, explore_draw: float) -> dict:
        stats = self._stats.get(key)
        if stats is None:
            return {"value": 0.0, "hit": None}
        bonus = MEMORY_BONUS * stats["success"]
        penalty = MEMORY_PENALTY * stats["reject"]
        explored = stats["reject"] > 0 and explore_draw < EXPLORE_RATE
        if explored:
            penalty = 0.0
        value = bonus - penalty
        hit = {
            "hypothesis": key,
            "success": stats["success"],
            "reject": stats["reject"],
            "value": round(value, 6),
            "explored": explored,
        }
        return {"value": value, "hit": hit}

    # {
    #   "責務": {"update": "Core の判定（受理か拒否か）から見立ての数を 1 つ増やす"},
    #   "処理": ["見立てがなければ作る", "受理なら成功数を、拒否なら拒否数を 1 増やす", "前後の値を記録として返す"],
    #   "引数": {"key": "見立てキー", "accepted": "受理されたなら True、IllegalMove なら False"},
    #   "戻り値": {"record": "hypothesis・cause・before・after を持つ更新記録"},
    #   "副作用": {"_stats": "見立ての数が変わる"}
    # }
    def update(self, key: str, accepted: bool) -> dict:
        before = dict(self._stats.get(key, {"success": 0, "reject": 0}))
        stats = self._stats.setdefault(key, {"success": 0, "reject": 0})
        if accepted:
            stats["success"] += 1
        else:
            stats["reject"] += 1
        return {
            "hypothesis": key,
            "cause": "accepted" if accepted else "illegal",
            "before": before,
            "after": dict(stats),
        }


# {
#   "責務": {"score_candidate": "1 つの候補に、雑音・取れる・沢山動く・見立ての加減点を足して点を付ける"},
#   "処理": ["中央寄りの小さな好みを足す", "取れると見えたら加点と reason を付ける", "移動先が多い駒なら加点と reason を付ける", "見立ての加減点を足す"],
#   "引数": {
#     "candidate": "perceive_candidates の候補",
#     "mobility": "駒ごとの粗い移動先数",
#     "memory": "EpisodeMemory",
#     "noise_draw": "雑音の乱数（候補ごとに決めた値）",
#     "explore_draw": "再探索の乱数（候補ごとに決めた値）"
#   },
#   "戻り値": {"scored": "candidate・score・reasons・memory_hits を持つ辞書"},
#   "副作用": {}
# }
def score_candidate(candidate: dict, mobility: dict, memory: EpisodeMemory, noise_draw: float, explore_draw: float) -> dict:
    reasons: list[str] = []
    file_no, _ = parse_square(candidate["to"] if candidate.get("drop") else candidate["from"])
    score = noise_draw * NOISE_WEIGHT - PREFERENCE_WEIGHT * abs(file_no - 5)
    if candidate["capture"]:
        score += CAPTURE_BONUS * candidate.get("capture_size", 1)
        reasons.append("can_capture")
    score += ADVANCE_WEIGHT * candidate.get("forward", 0)
    if candidate.get("king_gap") is not None:
        score += KING_NEAR_WEIGHT * (BOARD_SIZE - candidate["king_gap"])
    if candidate.get("reach_king"):
        score += KING_REACH_BONUS
        reasons.append("king_reach")
    score -= DANGER_WEIGHT * candidate.get("danger_size", 0)
    if candidate.get("drop"):
        score -= DROP_PENALTY
    if mobility[candidate["from"]] >= MANY_PLACES_THRESHOLD:
        score += MANY_PLACES_BONUS
        reasons.append("many_places")
    memory_hits: list[dict] = []
    adjusted = memory.adjustment(candidate["direction"], explore_draw)
    score += adjusted["value"]
    if adjusted["hit"] is not None:
        memory_hits.append(adjusted["hit"])
    return {
        "candidate": candidate,
        "score": round(score, 6),
        "reasons": reasons,
        "memory_hits": memory_hits,
    }


# {
#   "責務": {"best_of": "指定した候補の中で最も点の高いものを、同点は順序で決めて返す"},
#   "処理": ["各候補を採点する", "点の高い順、同点ならマス名の順に並べる", "先頭を返す"],
#   "引数": {
#     "candidates": "perceive_candidates の候補一覧",
#     "indices": "採点する候補の番号（候補一覧の中の位置）",
#     "mobility": "駒ごとの粗い移動先数",
#     "memory": "EpisodeMemory",
#     "draws": "候補ごとの (雑音, 再探索) の乱数の組の一覧（候補一覧と同じ長さ）"
#   },
#   "戻り値": {"best": "最も良い採点結果（候補が無ければ None）"},
#   "副作用": {}
# }
def best_of(candidates: list, indices: list, mobility: dict, memory: EpisodeMemory, draws: list) -> dict | None:
    if not indices:
        return None
    scored = [
        score_candidate(candidates[i], mobility, memory, draws[i][0], draws[i][1]) for i in indices
    ]
    scored.sort(key=lambda item: (-item["score"], item["candidate"]["from"], item["candidate"]["to"]))
    return scored[0]


# {
#   "責務": {"roll_distraction": "無駄な推論（みかん等）を、seed と設定から決めて発生させるか判定する"},
#   "処理": ["無効なら None を返す", "発生確率で発生を決める", "発生時は種類と budget への影響を決める"],
#   "引数": {"config": "KadokaConfig", "rng": "この手番の無駄な推論用の乱数生成器"},
#   "戻り値": {"event": "reason・budget_impact を持つ辞書。発生しなければ None"},
#   "副作用": {}
# }
def roll_distraction(config: KadokaConfig, rng: random.Random) -> dict | None:
    if not config.distraction_enabled:
        return None
    if rng.random() >= config.distraction_rate:
        return None
    reason = DISTRACTION_EVENTS[rng.randrange(len(DISTRACTION_EVENTS))]
    impact = min(config.max_budget_impact, config.exploration_budget - 1)
    return {"reason": reason, "budget_impact": impact}


# {
#   "責務": {"KadokaPlayer": "盤面から候補を作り、Core の拒否を受けて同一手番で刺し直す Player 本体"},
#   "処理": ["new_game で対局を始め、記憶を空にする", "begin_turn で盤面と無駄な推論を決める", "propose で候補を 1 つ出す", "report で Core の判定を受けて記憶と拒否候補を更新する", "end_game で記憶を破棄する"],
#   "フィールド": {
#     "config": "KadokaConfig",
#     "memory": "EpisodeMemory（一局限定）",
#     "trace": "この対局の Thought Trace（提案ごとの記録）"
#   },
#   "副作用": {"trace": "提案と判定の記録が増える", "memory": "判定ごとに変わる"},
#   "補足": "盤面を変更しない。合法性は Core が判定し、この Player は拒否を受け取るだけ"
# }
class KadokaPlayer:
    # {
    #   "責務": {"__init__": "設定を受け取り、対局前の状態を作る"},
    #   "処理": ["設定を保持する", "記憶・trace・手番の状態を空にする"],
    #   "引数": {"config": "KadokaConfig"},
    #   "副作用": {}
    # }
    def __init__(self, config: KadokaConfig) -> None:
        if not isinstance(config, KadokaConfig):
            raise KadokaError("config は KadokaConfig で指定してください")
        self.config = config
        self.memory = EpisodeMemory()
        self.trace: list[dict] = []
        self._game_id: str | None = None
        self._turn: int | None = None
        self._board: dict | None = None
        self._hand: dict = {}
        self._rejected: set[str] = set()
        self._attempt = 0
        self._cycle = 0
        self._limit_before = config.exploration_budget
        self._limit_after = config.exploration_budget
        self._distraction: dict | None = None
        self._pending: dict | None = None
        self._perceived: dict = {"candidates": [], "mobility": {}}

    # {
    #   "責務": {"_rng": "用途ごとに固定の乱数生成器を作る（同じ入力なら同じ列）"},
    #   "処理": ["seed・対局・手番・用途から文字列の seed を作る", "乱数生成器を返す"],
    #   "引数": {"label": "用途（distraction や attempt0 など）"},
    #   "戻り値": {"rng": "random.Random"}
    # }
    def _rng(self, label: str) -> random.Random:
        return random.Random(f"{self.config.seed}|{self._game_id}|{self._turn}|{label}")

    # {
    #   "責務": {"new_game": "新しい対局を始め、一局限定の記憶と trace を空へ戻す"},
    #   "処理": ["game_id を検査する", "memory を reset する", "trace と手番の状態を空にする"],
    #   "引数": {"game_id": "対局の識別子（空でない文字列）"},
    #   "副作用": {"memory": "空になる", "trace": "空になる"},
    #   "エラー": {"KadokaError": "game_id が空でない文字列でないとき"}
    # }
    def new_game(self, game_id: str) -> None:
        if not isinstance(game_id, str) or not game_id:
            raise KadokaError("game_id は空でない文字列で指定してください")
        self.memory.reset()
        self.trace = []
        self._game_id = game_id
        self._turn = None
        self._board = None
        self._hand = {}
        self._rejected = set()
        self._attempt = 0
        self._cycle = 0
        self._pending = None

    # {
    #   "責務": {"begin_turn": "手番の盤面を受け取り、無駄な推論の発生と検討 budget を決める"},
    #   "処理": ["対局中か検査する", "盤面を検査する", "拒否済み候補と再提出の回数を空にする", "無駄な推論を決め、検討 budget を計算する"],
    #   "引数": {"observation": "board を持つ辞書（マス名から {side, kind} への辞書）", "turn_no": "手番の番号（0 以上の整数）"},
    #   "副作用": {"_board": "盤面を保持する", "_distraction": "今手番の無駄な推論を保持する"},
    #   "エラー": {"KadokaError": "対局外、盤面・手番番号が不正なとき"}
    # }
    def begin_turn(self, observation: dict, turn_no: int) -> None:
        if self._game_id is None:
            raise KadokaError("new_game の前に begin_turn は呼べません")
        if not _is_int(turn_no) or turn_no < 0:
            raise KadokaError(f"turn_no は 0 以上の整数で指定してください: {turn_no!r}")
        if not isinstance(observation, dict) or "board" not in observation:
            raise KadokaError("observation は board を持つ辞書で指定してください")
        self._board = validate_board(observation["board"])
        self._hand = validate_hand(observation.get("hand"))
        self._turn = turn_no
        blind = self._rng("blocker")
        awareness = self.config.blocker_awareness
        self._perceived = perceive_candidates(self._board, self._hand, lambda square, df, dr: blind.random() < awareness)
        self._cycle += 1
        self._rejected = set()
        self._attempt = 0
        self._pending = None
        self._distraction = roll_distraction(self.config, self._rng("distraction"))
        self._limit_before = self.config.exploration_budget
        self._limit_after = self._limit_before
        if self._distraction is not None:
            self._limit_after = max(1, self._limit_before - self._distraction["budget_impact"])

    # {
    #   "責務": {"propose": "拒否済みを除いた候補から 1 つを選び、提案として返す"},
    #   "処理": ["再提出の上限に達していれば None を返す", "粗い候補を作り、拒否済みを除く", "無駄な推論の budget で検討数を絞る", "雑音・見立てを加えて採点し、先頭を選ぶ", "選択の理由（selected_here を含む）を trace に記録する"],
    #   "戻り値": {"action": "{from, to, key} の提案（key は候補の一意な記号）。候補が無い・上限に達したときは None"},
    #   "副作用": {"trace": "提案の記録が増える", "_pending": "判定待ちの提案を保持する"},
    #   "エラー": {"KadokaError": "begin_turn の前に呼ばれたとき"}
    # }
    def propose(self) -> dict | None:
        if self._board is None:
            raise KadokaError("begin_turn の前に propose は呼べません")
        if self._pending is not None:
            raise KadokaError("判定の報告（report）の前に propose は呼べません")
        if self._attempt >= self.config.retry_limit:
            self._record_stop("retry_limit")
            return None
        candidates, mobility = self._perceived["candidates"], self._perceived["mobility"]
        rng = self._rng(f"attempt{self._attempt}")
        draws = [(rng.random(), rng.random()) for _ in candidates]
        pool = [i for i, c in enumerate(candidates) if c["key"] not in self._rejected]
        # 検討する候補は、seed から決めた順に並べた先頭から取る（盤の端から順に見る偏りを避ける）。
        order = [rng.random() for _ in candidates]
        pool.sort(key=lambda i: order[i])
        full_choice = best_of(candidates, pool[: self.config.exploration_budget], mobility, self.memory, draws)
        chosen = best_of(candidates, pool[: self._limit_after], mobility, self.memory, draws)
        if chosen is None:
            self._record_stop("no_candidate")
            return None
        affected = full_choice["candidate"]["key"] != chosen["candidate"]["key"]
        entry = {
            "game_id": self._game_id,
            "turn": self._turn,
            "decision_cycle": self._cycle,
            "attempt": self._attempt,
            "candidate": {key: chosen["candidate"][key] for key in ("from", "to", "key", "piece", "capture", "direction", "drop", "promote")},
            "considered": min(len(pool), self._limit_after),
            "candidate_limit_before": self._limit_before,
            "candidate_limit_after": self._limit_after,
            "distraction": self._distraction,
            "distraction_affected_selection": affected,
            "reasons": chosen["reasons"] + ["selected_here"],
            "memory_hits": chosen["memory_hits"],
            "outcome": None,
            "memory_update": None,
        }
        self.trace.append(entry)
        self._pending = entry
        return {"from": entry["candidate"]["from"], "to": entry["candidate"]["to"], "key": entry["candidate"]["key"]}

    # {
    #   "責務": {"report": "Core の判定（受理か IllegalMove か）を受け、記憶と拒否済み候補を更新する"},
    #   "処理": ["判定待ちの提案があるか検査する", "見立ての成功・拒否を記憶に反映する", "拒否なら候補を拒否済みに加える", "再提出の回数を進め、trace に結果を書く"],
    #   "引数": {"accepted": "Core が受理したなら True、IllegalMove なら False"},
    #   "戻り値": {"record": "EpisodeMemory の更新記録"},
    #   "副作用": {"memory": "見立ての数が変わる", "_rejected": "拒否なら候補を加える", "trace": "結果が書き込まれる"},
    #   "補足": "盤面は変更しない。無駄な推論（distraction）は記憶へ渡さない",
    #   "エラー": {"KadokaError": "判定待ちの提案が無いとき"}
    # }
    def report(self, accepted: bool) -> dict:
        if self._pending is None:
            raise KadokaError("判定待ちの提案がありません")
        entry = self._pending
        record = self.memory.update(entry["candidate"]["direction"], bool(accepted))
        entry["outcome"] = "accepted" if accepted else "illegal"
        entry["memory_update"] = record
        if not accepted:
            self._rejected.add(entry["candidate"]["key"])
        self._attempt += 1
        self._pending = None
        return record

    # {
    #   "責務": {"end_game": "終局を受け、勝敗の理由を返し、一局限定の記憶を破棄する"},
    #   "処理": ["結果が win か lose か検査する", "memory を reset する", "対局中の状態を空にする"],
    #   "引数": {"result": "win または lose（Kadoka から見た勝敗）"},
    #   "戻り値": {"reason": "勝ちなら win、負けなら lose（presentation が台詞へ変換する）"},
    #   "副作用": {"memory": "空になる"},
    #   "エラー": {"KadokaError": "結果が不正なとき"}
    # }
    def end_game(self, result: str) -> str:
        if result not in GAME_RESULTS:
            raise KadokaError(f"結果は win か lose で指定してください: {result!r}")
        self.memory.reset()
        self._game_id = None
        self._board = None
        self._hand = {}
        self._pending = None
        return result

    # {
    #   "責務": {"end_draw": "引き分けの終局を受け、一局限定の記憶を破棄する（勝敗の判定には使わない）"},
    #   "処理": ["memory を reset する", "対局中の状態を空にする"],
    #   "戻り値": {"reason": "draw"},
    #   "副作用": {"memory": "空になる"}
    # }
    def end_draw(self) -> str:
        self.memory.reset()
        self._game_id = None
        self._board = None
        self._hand = {}
        self._pending = None
        return "draw"

    # {
    #   "責務": {"_record_stop": "提案を出せなかった理由を trace に残す"},
    #   "処理": ["停止理由を含む記録を追加する"],
    #   "引数": {"reason": "retry_limit（再提出の上限）または no_candidate（候補なし）"},
    #   "副作用": {"trace": "停止の記録が増える"}
    # }
    def _record_stop(self, reason: str) -> None:
        self.trace.append(
            {
                "game_id": self._game_id,
                "turn": self._turn,
                "decision_cycle": self._cycle,
                "attempt": self._attempt,
                "outcome": "stopped",
                "stop_reason": reason,
            }
        )


# {
#   "責務": {"split_telemetry": "trace を、legal game 用と rejected telemetry 用の 2 つに分ける"},
#   "処理": ["受理された提案だけを legal の記録（from・to・対局・手番）にする", "IllegalMove の提案だけを rejected の記録にする", "停止の記録は両方から外す"],
#   "引数": {"trace": "KadokaPlayer.trace"},
#   "戻り値": {"result": "legal（対局棋譜に入れる手）と rejected（別 sidecar の拒否記録）を持つ辞書"},
#   "副作用": {},
#   "補足": "rejected は legal の棋譜へ混入させない（#6 の分離）"
# }
def split_telemetry(trace: list[dict]) -> dict:
    legal = [
        {"game_id": e["game_id"], "turn": e["turn"], "from": e["candidate"]["from"], "to": e["candidate"]["to"]}
        for e in trace
        if e.get("outcome") == "accepted"
    ]
    rejected = [e for e in trace if e.get("outcome") == "illegal"]
    return {"legal": legal, "rejected": rejected}


# {
#   "責務": {"build_provenance": "データセットの出所として、版・seed・設定を記録する辞書を作る"},
#   "処理": ["生成元の名前と版を入れる", "seed と設定の全項目を入れる"],
#   "引数": {"config": "KadokaConfig"},
#   "戻り値": {"provenance": "generator・kadoka_version・seed・config を持つ辞書"},
#   "副作用": {},
#   "補足": "Dataset Registry への登録は未接続（#13 側の作業）"
# }
def build_provenance(config: KadokaConfig) -> dict:
    return {
        "generator": "obake_kadoka",
        "kadoka_version": KADOKA_VERSION,
        "seed": config.seed,
        "config": asdict(config),
    }
