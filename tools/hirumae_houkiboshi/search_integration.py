#!/usr/bin/env python3
"""探索エンジンが返す候補手ごとの評価値・読み筋に、結果分布とリスク方針を重ねて 1 手を選ぶ（#308）。

エンジン側（kadoka_usi_engine の CandidateReport）は、根の全候補手について、全幅の窓で求めた
正確な評価値（cp）と読み筋を返す。本モジュールは次の手順で着手を選ぶ。

1. 評価値が最善手から margin（cp）以内の候補だけを残す（通常の minimax の意味を壊さない範囲）。
2. 各候補の読み筋の末端の局面を、学習済みの分布 Value で評価する（手番側の視点へ揃える）。
3. 詰みを示す評価値は、証明済みの勝ち・負けとして扱う（分布より優先する）。
4. 局面の文脈（優勢・劣勢、段階、残り時間、不確実性）から方針を決め、残った候補を採点して選ぶ。

標準ライブラリと numpy だけを使う。プロセスの入出力は usi_engine.py が受け持つ。
"""

from __future__ import annotations

import copy
from dataclasses import dataclass
from typing import Any, Optional, Sequence

import numpy as np

from distribution import DEFAULT_CVAR_ALPHA, CategoricalDistribution, risk_metrics
from game_replay import BASE_TYPES, BLACK, STARTPOS_BOARD, WHITE, Board, ReplayError, state_features
from learner import SUPPORT, DistValueModel
from risk_policy import GameContext, RiskPolicyError, select_policy_name
from selector import PROVEN_LOSS, PROVEN_WIN, Candidate, SelectionResult, select_move

# 詰みを示す評価値の下限。エンジンの詰み点（約 100 万）から手数を引いた値がこれ以上なら、勝ち（負けは符号反転）。
MATE_SCORE_THRESHOLD = 900000  # 初期値。実測で決める（#308）
# 最善手からこの評価値（cp）以内の候補だけを方針の採点にかける。既定値は #308 の A/B で決める。
DEFAULT_MARGIN_CP = 30  # 初期値。実測で決める（#308）
# 手数の段階の境界（手数がこの値未満なら序盤・中盤。#308 で実測後に定める）。
OPENING_PLIES = 30  # 初期値。実測で決める（#308）
MIDDLE_PLIES = 100  # 初期値。実測で決める（#308）
# 残り時間が分からない（ノード数だけの指定）時に使う、短時間ではない値（ミリ秒）。
UNKNOWN_REMAINING_MS = 60000  # 初期値。実測で決める（#308）
# 方針の指定値。adaptive は文脈から決める。
POLICY_ADAPTIVE = "adaptive"
# 探索の評価値（cp）を期待値へ換算する尺度（tanh(cp / 尺度)）。0 は固定せず、末端の局面の分布をそのまま使う。
# 既定値は #308 の A/B の結果で決める（初期値の 600 は歩 6 枚分で期待値が約 0.76 になる値）。
DEFAULT_ANCHOR_SCALE_CP = 600.0  # 初期値。実測で決める（#308）
# 傾き付けの探索範囲と、目標の期待値を支持点の端から離す幅。
_TILT_LIMIT = 80.0  # 初期値。実測で決める（#308）
_TARGET_MARGIN = 1e-3  # 初期値。実測で決める（#308）


# 追加探索の対象にする候補の数と、分散の下限（#308 の A/B で決める初期値）。
DEFAULT_EXTRA_TOPK = 3  # 初期値。実測で決める（#308）
EXTRA_SEARCH_VARIANCE = 0.25  # 初期値。実測で決める（#308）
# リスク感応の backup のリスク係数（標準偏差 1 つ分を何点として差し引くか。#308 の A/B で決める初期値）。
DEFAULT_RISK_LAMBDA = 0.5  # 初期値。実測で決める（#308）


class IntegrationError(ValueError):
    pass


# {
#   "責務": {"CandidateLine": "エンジンが返した候補手 1 件（順位・深さ・評価値・読み筋）を保持する"},
#   "フィールド": {"rank": "評価値の降順での順位（1 始まり）", "depth": "完了した深さ", "score": "手番側の視点の評価値（cp）", "pv": "読み筋（USI の手の列。先頭が候補手）"},
#   "副作用": "なし（不変オブジェクト）"
# }
@dataclass(frozen=True)
class CandidateLine:
    rank: int
    depth: int
    score: int
    pv: tuple[str, ...]


# {
#   "責務": {"parse_candidate_line": "info multipv 行を CandidateLine にする"},
#   "処理": ["multipv・depth・score cp・pv の各語を読む", "info multipv で始まらない行は None を返す"],
#   "引数": {"line": "エンジンの 1 行"},
#   "戻り値": {"candidate": "CandidateLine。対象外の行は None"},
#   "エラー": {"IntegrationError": "info multipv 行だが項目が欠けている・数値でない時に送出される"}
# }
def parse_candidate_line(line: str) -> Optional[CandidateLine]:
    tokens = line.split()
    if len(tokens) < 3 or tokens[0] != "info" or tokens[1] != "multipv":
        return None
    try:
        rank = int(tokens[2])
        depth = int(tokens[tokens.index("depth") + 1])
        score = int(tokens[tokens.index("score") + 2])
        pv_at = tokens.index("pv")
    except (ValueError, IndexError) as exc:
        raise IntegrationError(f"info multipv 行を読めません: {line}") from exc
    pv = tuple(tokens[pv_at + 1:])
    if not pv:
        raise IntegrationError(f"読み筋が空です: {line}")
    return CandidateLine(rank, depth, score, pv)


# {
#   "責務": {"parse_sfen": "SFEN 全体（盤面・手番・持ち駒・手数）から、盤と手番と開始の手数を作る"},
#   "処理": ["盤面部分を Board にする", "手番 b・w を先手・後手にする", "持ち駒の文字列（例 2P3p）を手持ちへ入れる", "手数から開始の手数（手数 - 1）を求める"],
#   "引数": {"text": "SFEN 文字列（空白区切りの 4 語）"},
#   "戻り値": {"board": "盤", "mover": "手番側", "ply": "開始局面の手数（0 始まり）"},
#   "エラー": {"ReplayError": "形式が不正な時に送出される"}
# }
def parse_sfen(text: str) -> tuple[Board, str, int]:
    parts = text.split()
    if len(parts) < 3:
        raise ReplayError("sfen の語が足りません")
    board = Board.from_sfen_board(parts[0])
    if parts[1] not in ("b", "w"):
        raise ReplayError("sfen の手番が不正です")
    mover = BLACK if parts[1] == "b" else WHITE
    if parts[2] != "-":
        count = ""
        for ch in parts[2]:
            if ch.isdigit():
                count += ch
                continue
            side = BLACK if ch.isupper() else WHITE
            base = ch.upper()
            if base not in BASE_TYPES:
                raise ReplayError(f"持ち駒の文字が不正です: {ch}")
            board.hands[side][base] += int(count) if count else 1
            count = ""
    ply = int(parts[3]) - 1 if len(parts) >= 4 and parts[3].isdigit() else 0
    return board, mover, max(0, ply)


# {
#   "責務": {"PositionTracker": "USI の position コマンドから、現在の盤・手番・手数を追う"},
#   "処理": ["startpos か sfen の局面を作る", "moves を順に適用して手番を入れ替える"],
#   "フィールド": {"board": "現在の盤", "mover": "手番側", "ply": "開始局面からの通算手数"},
#   "副作用": "set_position は盤・手番・手数を置き換える",
#   "エラー": {"ReplayError": "局面や手が読めない時に送出される。その時は直前の局面を保つ"}
# }
class PositionTracker:
    # {
    #   "責務": {"__init__": "平手の開始局面で初期化する"},
    #   "処理": ["startpos と同じ局面を作る"]
    # }
    def __init__(self) -> None:
        self.board = Board.from_sfen_board(STARTPOS_BOARD)
        self.mover = BLACK
        self.ply = 0

    # {
    #   "責務": {"set_position": "position コマンドの語から局面を作り直す"},
    #   "処理": ["startpos か sfen を読む", "moves の各手を適用する（手番は交互）", "成功した時だけ状態を置き換える"],
    #   "引数": {"tokens": "position コマンドの語の列（先頭は position）"},
    #   "副作用": "成功時だけ board・mover・ply を置き換える",
    #   "エラー": {"ReplayError": "形式が不正、または手が適用できない時に送出される"}
    # }
    def set_position(self, tokens: Sequence[str]) -> None:
        if len(tokens) < 2:
            raise ReplayError("position の語が足りません")
        index = 2
        if tokens[1] == "startpos":
            board, mover, ply = Board.from_sfen_board(STARTPOS_BOARD), BLACK, 0
        elif tokens[1] == "sfen":
            end = tokens.index("moves") if "moves" in tokens else len(tokens)
            board, mover, ply = parse_sfen(" ".join(tokens[2:end]))
            index = end
        else:
            raise ReplayError("position は startpos か sfen を指定してください")
        if index < len(tokens):
            if tokens[index] != "moves":
                raise ReplayError("position の形式が不正です")
            for move in tokens[index + 1:]:
                board.apply_move(move, mover)
                mover = WHITE if mover == BLACK else BLACK
                ply += 1
        self.board, self.mover, self.ply = board, mover, ply


# {
#   "責務": {"copy_board": "盤を独立に複製する（読み筋の途中を試す時に元を壊さないため）"},
#   "引数": {"board": "複製元"},
#   "戻り値": {"board": "複製した盤"}
# }
def copy_board(board: Board) -> Board:
    return Board(squares=dict(board.squares), hands=copy.deepcopy(board.hands))


# {
#   "責務": {"leaf_features": "局面から読み筋を最後まで進め、末端の局面の特徴量と、末端が根と逆の手番かを返す"},
#   "処理": ["盤を複製する", "読み筋の手を交互の手番で適用する", "末端の手番側と手数で特徴量を作る"],
#   "引数": {"board": "根の盤", "mover": "根の手番側", "ply": "根の手数", "pv": "読み筋（USI の手の列）"},
#   "戻り値": {"features": "末端局面の特徴量", "flipped": "末端の手番が根と逆なら真（読み筋の長さが奇数）"},
#   "エラー": {"ReplayError": "読み筋の手が適用できない時に送出される"}
# }
def leaf_features(board: Board, mover: str, ply: int, pv: Sequence[str]) -> tuple[np.ndarray, bool]:
    walk = copy_board(board)
    side = mover
    for move in pv:
        walk.apply_move(move, side)
        side = WHITE if side == BLACK else BLACK
    return state_features(walk, side, ply + len(pv)), side != mover


# {
#   "責務": {"tilt_to_mean": "支持点を変えずに確率を指数で傾け、期待値が目標になる分布にする（探索の評価値に分布の形を合わせる）"},
#   "処理": ["目標を支持点の範囲の内側へ丸める", "傾き λ を二分法で求める（期待値は λ に対して単調増加）", "p_i * exp(λ v_i) を正規化する"],
#   "引数": {"support": "支持点（昇順）", "probs": "確率", "target": "目標の期待値"},
#   "戻り値": {"probs": "傾けた確率（和は 1）"}
# }
def tilt_to_mean(support: np.ndarray, probs: np.ndarray, target: float) -> np.ndarray:
    low, high = float(support[0]) + _TARGET_MARGIN, float(support[-1]) - _TARGET_MARGIN
    goal = min(max(target, low), high)

    def tilted(lam: float) -> np.ndarray:
        logits = np.log(np.maximum(probs, 1e-300)) + lam * support
        logits -= logits.max()
        weights = np.exp(logits)
        return weights / weights.sum()

    lo, hi = -_TILT_LIMIT, _TILT_LIMIT
    for _ in range(60):
        mid = 0.5 * (lo + hi)
        if float(tilted(mid) @ support) < goal:
            lo = mid
        else:
            hi = mid
    return tilted(0.5 * (lo + hi))


# {
#   "責務": {"phase_of": "手数から局面の段階（opening・middle・endgame）を決める"},
#   "引数": {"ply": "通算手数"},
#   "戻り値": {"phase": "段階の名前"}
# }
def phase_of(ply: int) -> str:
    if ply < OPENING_PLIES:
        return "opening"
    if ply < MIDDLE_PLIES:
        return "middle"
    return "endgame"


# {
#   "責務": {"remaining_ms_from_go": "go の語から、手番側の残り時間（ミリ秒）を読む"},
#   "処理": ["movetime があればそれを使う", "なければ手番側の btime・wtime と byoyomi の和を使う", "どれも無ければ UNKNOWN_REMAINING_MS を返す"],
#   "引数": {"tokens": "go コマンドの語の列", "mover": "手番側"},
#   "戻り値": {"remaining_ms": "残り時間（0 以上）"}
# }
def remaining_ms_from_go(tokens: Sequence[str], mover: str) -> int:
    values: dict[str, int] = {}
    for i in range(1, len(tokens) - 1):
        if tokens[i] in ("movetime", "btime", "wtime", "byoyomi") and tokens[i + 1].lstrip("-").isdigit():
            values[tokens[i]] = max(0, int(tokens[i + 1]))
    if "movetime" in values:
        return values["movetime"]
    own = "btime" if mover == BLACK else "wtime"
    if own in values or "byoyomi" in values:
        return values.get(own, 0) + values.get("byoyomi", 0)
    return UNKNOWN_REMAINING_MS


# {
#   "責務": {"IntegrationResult": "統合した選択の結果と、検証用の記録を保持する"},
#   "フィールド": {
#     "move": "選んだ手（USI）", "selection": "SelectionResult（forced の場合も含む）", "scalar_best": "評価値が最大の手",
#     "deviated": "scalar_best と違う手を選んだか", "considered": "方針の採点にかけた候補数", "total": "全候補数",
#     "root_advantage": "根の局面の期待値（手番側視点）", "policy": "使った方針の名前", "chosen_score_cp": "選んだ手の評価値（cp）",
#     "best_score_cp": "最善手の評価値（cp）",
#     "details": "方針の採点にかけた候補ごとの記録（手・評価値・読み筋・証明結果・危険度指標。Expert の報告に使う）"
#   },
#   "副作用": "なし（不変オブジェクト）"
# }
@dataclass(frozen=True)
class IntegrationResult:
    move: str
    selection: SelectionResult
    scalar_best: str
    deviated: bool
    considered: int
    total: int
    root_advantage: float
    policy: str
    chosen_score_cp: int
    best_score_cp: int
    details: tuple[dict[str, Any], ...] = ()

    # {
    #   "責務": {"to_record": "トレースファイルへ書ける辞書にする"},
    #   "戻り値": {"record": "JSON に変換できる辞書"}
    # }
    def to_record(self) -> dict[str, Any]:
        return {
            "move": self.move,
            "scalar_best": self.scalar_best,
            "deviated": self.deviated,
            "considered": self.considered,
            "total": self.total,
            "root_advantage": round(self.root_advantage, 4),
            "policy": self.policy,
            "reason": self.selection.reason,
            "chosen_score_cp": self.chosen_score_cp,
            "best_score_cp": self.best_score_cp,
        }


# {
#   "責務": {"choose_with_distributions": "候補手の評価値・読み筋に結果分布を重ね、リスク方針で 1 手を選ぶ"},
#   "処理": [
#     "候補を評価値の降順（同点は元の順）に整える",
#     "最善手から margin_cp 以内の候補だけを残す（詰みは常に残す）",
#     "根の局面と各候補の読み筋の末端を、分布 Value で一括評価する",
#     "末端が逆の手番なら分布を反転して根の手番側の視点にそろえる",
#     "詰みの評価値を証明済みの勝ち・負けにする",
#     "policy が adaptive なら文脈から方針を決め、そうでなければ固定の方針で selector.select_move を呼ぶ"
#   ],
#   "引数": {
#     "model": "学習済みの分布 Value", "tracker": "現在の局面", "lines": "候補手の列（空でない）", "remaining_ms": "残り時間",
#     "margin_cp": "採点にかける評価値の幅（0 以上）", "policy": "adaptive か、ev・safe・upside のいずれか",
#     "anchor_scale_cp": "0 より大きければ、各候補の分布の期待値を tanh(評価値 / 尺度) に合わせて傾ける（期待値は探索、形は分布 Value から）。0 なら末端の分布をそのまま使う"
#   },
#   "戻り値": {"result": "IntegrationResult"},
#   "エラー": {"IntegrationError": "候補が空・margin が負・方針が不明な時に送出される", "ReplayError": "読み筋が適用できない時に送出される"}
# }
def choose_with_distributions(
    model: DistValueModel,
    tracker: PositionTracker,
    lines: Sequence[CandidateLine],
    remaining_ms: int,
    margin_cp: int = DEFAULT_MARGIN_CP,
    policy: str = POLICY_ADAPTIVE,
    anchor_scale_cp: float = 0.0,
) -> IntegrationResult:
    if not lines:
        raise IntegrationError("候補が空です")
    if margin_cp < 0:
        raise IntegrationError("margin_cp は 0 以上で指定してください")
    if anchor_scale_cp < 0:
        raise IntegrationError("anchor_scale_cp は 0 以上で指定してください")
    ordered = sorted(lines, key=lambda line: (-line.score, line.rank))
    best = ordered[0]
    kept = [line for line in ordered if best.score - line.score <= margin_cp or abs(line.score) >= MATE_SCORE_THRESHOLD]
    # 根と各候補の末端を一括で評価する（先頭の行が根）。
    root_features = state_features(tracker.board, tracker.mover, tracker.ply)
    rows = [root_features]
    flips: list[bool] = []
    for line in kept:
        features, flipped = leaf_features(tracker.board, tracker.mover, tracker.ply, line.pv)
        rows.append(features)
        flips.append(flipped)
    probs = model.predict_probs(np.vstack(rows))
    support = tuple(float(v) for v in SUPPORT)
    root_dist = CategoricalDistribution(support, tuple(float(p) for p in probs[0]))
    candidates: list[Candidate] = []
    details: list[dict[str, Any]] = []
    for line, flipped, row in zip(kept, flips, probs[1:]):
        dist: Any = CategoricalDistribution(support, tuple(float(p) for p in row))
        if flipped:
            dist = dist.flipped()
        if anchor_scale_cp > 0:
            # 期待値を探索の評価値に合わせ、形（分散・下側の裾）だけを分布 Value から得る。
            target = float(np.tanh(line.score / anchor_scale_cp))
            dist = CategoricalDistribution(
                dist.support, tuple(float(p) for p in tilt_to_mean(np.asarray(dist.support), np.asarray(dist.probs), target))
            )
        proven = PROVEN_WIN if line.score >= MATE_SCORE_THRESHOLD else PROVEN_LOSS if line.score <= -MATE_SCORE_THRESHOLD else None
        candidates.append(Candidate(line.pv[0], dist, proven))
        details.append(
            {
                "move": line.pv[0],
                "pv": list(line.pv),
                "depth": line.depth,
                "score_cp": line.score,
                "proven": proven,
                "metrics": risk_metrics(dist, DEFAULT_CVAR_ALPHA),
            }
        )
    advantage = root_dist.mean()
    context = GameContext(
        advantage=min(1.0, max(-1.0, advantage)),
        phase=phase_of(tracker.ply),
        remaining_ms=max(0, remaining_ms),
        uncertainty=root_dist.variance(),
    )
    if policy == POLICY_ADAPTIVE:
        selection = select_move(candidates, context)
    else:
        try:
            selection = select_move(candidates, context, policy_name=policy)
        except RiskPolicyError as exc:
            raise IntegrationError(str(exc)) from exc
    chosen_line = next(line for line in kept if line.pv[0] == selection.move)
    return IntegrationResult(
        move=selection.move,
        selection=selection,
        scalar_best=best.pv[0],
        deviated=selection.move != best.pv[0],
        considered=len(kept),
        total=len(lines),
        root_advantage=advantage,
        policy=selection.policy if selection.policy != "forced" else select_policy_name(context),
        chosen_score_cp=chosen_line.score,
        best_score_cp=best.score,
        details=tuple(details),
    )


# 探索の予算を表す go の語（ノード数か、1 手の時間）。
BUDGET_KEYS = ("nodes", "movetime", "byoyomi")


# {
#   "責務": {"go_budget": "go の語から、探索の予算の種類と値を読む"},
#   "処理": ["nodes・movetime・byoyomi のうち最初に見つかった語の値を返す"],
#   "引数": {"tokens": "go の語の列"},
#   "戻り値": {"budget": "(語, 1 以上の整数)。無ければ None"}
# }
def go_budget(tokens: Sequence[str]) -> Optional[tuple[str, int]]:
    for i in range(1, len(tokens) - 1):
        if tokens[i] in BUDGET_KEYS and tokens[i + 1].isdigit() and int(tokens[i + 1]) >= 1:
            return tokens[i], int(tokens[i + 1])
    return None


# {
#   "責務": {"go_nodes": "go の語から nodes の値を読む"},
#   "引数": {"tokens": "go の語の列"},
#   "戻り値": {"nodes": "1 以上の整数。無ければ None"}
# }
def go_nodes(tokens: Sequence[str]) -> Optional[int]:
    budget = go_budget(tokens)
    return budget[1] if budget and budget[0] == "nodes" else None


# {
#   "責務": {"with_budget": "go の語の予算（nodes・movetime・byoyomi のいずれか）を別の値にした列を返す"},
#   "引数": {"tokens": "go の語の列", "value": "新しい予算（1 以上に丸める）"},
#   "戻り値": {"tokens": "置き換えた語の列"}
# }
def with_budget(tokens: Sequence[str], value: int) -> list[str]:
    out = list(tokens)
    for i in range(1, len(out) - 1):
        if out[i] in BUDGET_KEYS and out[i + 1].isdigit():
            out[i + 1] = str(max(1, value))
            break
    return out


# {
#   "責務": {"with_nodes": "go の語の予算を別の値にした列を返す（with_budget の別名。nodes 用の呼び出しを保つ）"},
#   "引数": {"tokens": "go の語の列", "nodes": "新しい予算"},
#   "戻り値": {"tokens": "置き換えた語の列"}
# }
def with_nodes(tokens: Sequence[str], nodes: int) -> list[str]:
    return with_budget(tokens, nodes)


# {
#   "責務": {"extra_search_targets": "分散が大きく証明済みでない候補のうち、分散の大きい順に上位 k 手を返す（追加探索の対象）"},
#   "引数": {"details": "IntegrationResult.details", "topk": "最大の手数", "variance_min": "分散の下限"},
#   "戻り値": {"moves": "手の列（分散の降順）"}
# }
def extra_search_targets(details: Sequence[dict[str, Any]], topk: int, variance_min: float) -> list[str]:
    pool = [d for d in details if d["proven"] is None and d["metrics"]["variance"] >= variance_min]
    pool.sort(key=lambda d: -d["metrics"]["variance"])
    return [d["move"] for d in pool[:topk]]


# {
#   "責務": {"apply_refined_scores": "追加探索で更新した評価値を、候補の列へ反映する"},
#   "引数": {"lines": "候補の列", "refined": "手から新しい評価値への辞書"},
#   "戻り値": {"lines": "評価値を置き換えた候補の列（読み筋は元のまま）"}
# }
def apply_refined_scores(lines: Sequence[CandidateLine], refined: dict[str, int]) -> list[CandidateLine]:
    return [
        CandidateLine(line.rank, line.depth, refined[line.pv[0]], line.pv) if line.pv[0] in refined else line
        for line in lines
    ]
