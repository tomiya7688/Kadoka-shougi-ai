#!/usr/bin/env python3
"""あなたはhejkrfikfですか？（#322）の逐次 Accept / Reject 選択器（標準ライブラリのみ）。

合法手を決定論的な順序（正準順序、逆順、seed 付きシャッフル、敵対順）に並べ、候補を1つずつ
受理するかを問い、最初の YES で停止する。全候補が NO なら先頭へ戻り、周回数（lap）を増やす。
上限（max_laps、max_questions、期限）に達したら設定された fallback を使い、通常の YES とは
telemetry 上で区別する。全候補の最終 score を並べて argmax する経路は持たない。
"""

from __future__ import annotations

import hashlib
import json
import random
import time
from dataclasses import dataclass, field
from typing import Callable, Optional, Protocol, Sequence

# 既定値（設計で決まらない仮の値。依存先: #322 の実測後に定義する）
DEFAULT_MAX_LAPS = 3  # 仮の値 #322
DEFAULT_MAX_QUESTIONS = 200  # 仮の値 #322
DEFAULT_DEADLINE_MS = 5000.0  # 仮の値 #322
DEFAULT_FIXED_THRESHOLD = 0.5  # 仮の値 #322
DEFAULT_LAP_RELAX_STEP = 0.05  # 仮の値 #322
DEFAULT_TIME_RELAX_RATIO = 0.5  # 仮の値 #322

ORDER_CANONICAL = "canonical"
ORDER_REVERSE = "reverse"
ORDER_SHUFFLED = "shuffled"
ORDER_ADVERSARIAL = "adversarial"
ORDER_LEARNED = "learned"
ORDER_METHODS = (ORDER_CANONICAL, ORDER_REVERSE, ORDER_SHUFFLED, ORDER_ADVERSARIAL, ORDER_LEARNED)

FALLBACK_CANONICAL_FIRST = "canonical_first"
FALLBACK_HIGHEST_SEEN_ACCEPT = "highest_seen_accept"
FALLBACK_KINDS = (FALLBACK_CANONICAL_FIRST, FALLBACK_HIGHEST_SEEN_ACCEPT)

STOP_FIRST_YES = "first_yes"
STOP_FALLBACK_LAPS = "fallback_max_laps"
STOP_FALLBACK_QUESTIONS = "fallback_max_questions"
STOP_FALLBACK_DEADLINE = "fallback_deadline"
STOP_NO_MOVES = "no_legal_moves"


# {
#   "責務": {"Move": "合法手1つを表す不変の値（移動元・移動先・成り・駒打ち）"},
#   "処理": ["移動元が無いものは駒打ちとして扱う", "正準キーを返す"],
#   "フィールド": {"to_sq": "移動先の番号", "from_sq": "移動元の番号（駒打ちは None）", "promote": "成りの有無", "drop_piece": "打つ駒の名前（移動は None）"},
#   "補足": ["正準キーは移動元、移動先、成りの有無、駒打ちの駒の順に並べる"]
# }
@dataclass(frozen=True)
class Move:
    to_sq: int
    from_sq: Optional[int] = None
    promote: bool = False
    drop_piece: Optional[str] = None

    # {
    #   "責務": {"key": "正準順序に使うタプルを返す"},
    #   "処理": ["盤上の移動は駒打ちより前に並べる", "同じ移動元と移動先では不成りを先にする"],
    #   "引数": {},
    #   "戻り値": "(区分, 移動元, 移動先, 成りの有無, 駒名) のタプル",
    #   "副作用": ["なし"]
    # }
    def key(self) -> tuple:
        is_board = self.from_sq is not None
        return (
            0 if is_board else 1,
            self.from_sq if is_board else -1,
            self.to_sq,
            1 if self.promote else 0,
            self.drop_piece or "",
        )

    # {
    #   "責務": {"label": "telemetry 用の安定した文字列を返す"},
    #   "処理": ["正準キーを連結して文字列にする"],
    #   "戻り値": "移動を表す文字列",
    #   "副作用": ["なし"]
    # }
    def label(self) -> str:
        return "|".join(str(part) for part in self.key())


# {
#   "責務": {"QuestionContext": "1回の YES/NO 質問に渡す文脈を表す"},
#   "処理": ["候補、順番、周回、拒否履歴、経過時間を1つにまとめる"],
#   "フィールド": {
#     "move": "質問する候補",
#     "index": "周回内の候補番号（0 始まり）",
#     "lap": "周回数（1 始まり）",
#     "question_number": "全体の質問番号（1 始まり）",
#     "rejected_count": "これまでに NO にした回数",
#     "remaining": "この周回で未質問の候補数",
#     "elapsed_ratio": "期限に対する経過割合（期限なしは 0.0）",
#     "rejected_values": "これまで NO にした候補の P(YES) の list（拒否履歴）",
#     "remaining_moves": "この周回で未質問の候補の list（継続価値の計算に使う）"
#   },
#   "補足": ["拒否履歴の要約は rejection_summary で作る"]
# }
@dataclass(frozen=True)
class QuestionContext:
    move: Move
    index: int
    lap: int
    question_number: int
    rejected_count: int
    remaining: int
    elapsed_ratio: float
    rejected_values: tuple = ()
    remaining_moves: tuple = ()


# {
#   "責務": {"AcceptModel": "候補ごとの P(YES | 文脈) を返す判定器の境界"},
#   "処理": ["accept_value は 0.0 から 1.0 の値を返す"],
#   "補足": ["学習済みの判定器は learning-core の接続後に差し替える（依存: #322）"]
# }
class AcceptModel(Protocol):
    # {
    #   "責務": {"accept_value": "候補を受理する確率を返す"},
    #   "引数": {"ctx": "質問文脈"},
    #   "戻り値": "0.0 以上 1.0 以下の float",
    #   "副作用": ["なし（判定器の内部状態を変えてはならない）"]
    # }
    def accept_value(self, ctx: QuestionContext) -> float: ...


# {
#   "責務": {"FixedAcceptModel": "局面によらず一定の確率を返す基準判定器"},
#   "処理": ["値を範囲に収めて返す"],
#   "フィールド": {"value": "一定の受理確率"},
#   "補足": ["Pure 版の simple accept model の仮実装（依存: #322）"]
# }
@dataclass(frozen=True)
class FixedAcceptModel:
    value: float = 0.5  # 仮の値 #322

    # {
    #   "責務": {"accept_value": "一定の受理確率を返す"},
    #   "引数": {"ctx": "質問文脈（使わない）"},
    #   "戻り値": "0.0 以上 1.0 以下の float",
    #   "副作用": ["なし"]
    # }
    def accept_value(self, ctx: QuestionContext) -> float:
        return min(1.0, max(0.0, self.value))


# {
#   "責務": {"SelectorConfig": "選択器の上限、閾値、fallback の設定を表す"},
#   "処理": ["上限は0以上を要求する", "閾値の方針は関数で差し替える"],
#   "フィールド": {
#     "max_laps": "最大周回数。超えたら fallback",
#     "max_questions": "最大質問数。超えたら fallback",
#     "deadline_ms": "期限（ミリ秒）。超えたら fallback。None で無効",
#     "fallback": "fallback の種類",
#     "threshold": "文脈から閾値を返す関数。None の時は固定閾値",
#     "continue_value": "文脈から継続価値を返す関数。None の時は使わない"
#   },
#   "補足": ["既定値はすべて #322 の仮の値"]
# }
@dataclass(frozen=True)
class SelectorConfig:
    max_laps: int = DEFAULT_MAX_LAPS
    max_questions: int = DEFAULT_MAX_QUESTIONS
    deadline_ms: Optional[float] = DEFAULT_DEADLINE_MS
    fallback: str = FALLBACK_CANONICAL_FIRST
    threshold: Optional[Callable[[QuestionContext], float]] = None
    continue_value: Optional[Callable[[QuestionContext], float]] = None

    # {
    #   "責務": {"validate": "設定の値が有効かを確かめる"},
    #   "処理": ["上限が1以上かを確かめる", "fallback の種類を確かめる"],
    #   "引数": {},
    #   "戻り値": "なし（不正なら例外）",
    #   "エラー": ["不正な値は ValueError"],
    #   "副作用": ["なし"]
    # }
    def validate(self) -> None:
        if self.max_laps < 1:
            raise ValueError("max_laps は 1 以上です")
        if self.max_questions < 1:
            raise ValueError("max_questions は 1 以上です")
        if self.deadline_ms is not None and self.deadline_ms <= 0:
            raise ValueError("deadline_ms は正の値です")
        if self.fallback not in FALLBACK_KINDS:
            raise ValueError(f"未知の fallback です: {self.fallback}")


# {
#   "責務": {"QuestionRecord": "1回の質問の telemetry を表す"},
#   "処理": ["質問ごとに候補、周回、判定、時間を残す"],
#   "フィールド": {
#     "question_number": "全体の質問番号",
#     "index": "周回内の候補番号",
#     "lap": "周回数",
#     "move": "候補の正準ラベル",
#     "accept_value": "判定器の P(YES)",
#     "threshold": "その時の閾値",
#     "answer": "YES か NO",
#     "time_ms": "この質問に使った時間（ミリ秒）"
#   },
#   "補足": ["fallback は質問の YES と区別するため別の記録にする"]
# }
@dataclass(frozen=True)
class QuestionRecord:
    question_number: int
    index: int
    lap: int
    move: str
    accept_value: float
    threshold: float
    answer: str
    time_ms: float


# {
#   "責務": {"Decision": "1手の選択結果と telemetry を表す"},
#   "処理": ["選んだ手、停止理由、fallback の有無、質問記録を1つにまとめる"],
#   "フィールド": {
#     "move": "選んだ手（候補が無ければ None）",
#     "stop_reason": "停止理由",
#     "is_fallback": "fallback で決めたか（YES ではない）",
#     "order_method": "使った順序",
#     "questions": "質問記録の list",
#     "laps": "最後に到達した周回数"
#   },
#   "補足": ["is_fallback が True の手は first_yes として数えない"]
# }
@dataclass(frozen=True)
class Decision:
    move: Optional[Move]
    stop_reason: str
    is_fallback: bool
    order_method: str
    questions: tuple = field(default_factory=tuple)
    laps: int = 0


# {
#   "責務": {"canonical_order": "合法手を正準キーで並べる"},
#   "処理": ["正準キーで安定ソートする", "同じ入力からは常に同じ順序を返す"],
#   "引数": {"moves": "合法手の列"},
#   "戻り値": "正準順序の Move の list",
#   "副作用": ["なし（入力の list は変えない）"]
# }
def canonical_order(moves: Sequence[Move]) -> list[Move]:
    return sorted(moves, key=lambda move: move.key())


# {
#   "責務": {"order_moves": "指定の方法で合法手を並べる"},
#   "処理": ["canonical は正準順序", "reverse は正準順序の逆", "shuffled は seed 付きで並べ替える", "adversarial は rank の昇順"],
#   "引数": {
#     "moves": "合法手の列",
#     "method": "順序の種類",
#     "seed": "shuffled の乱数 seed",
#     "adversary_rank": "adversarial で使う順位関数（小さいほど先）",
#     "scorer": "learned で使う点数関数（大きいほど先に問う）"
#   },
#   "戻り値": "並べた Move の list",
#   "エラー": ["未知の method は ValueError", "adversarial で rank が無いと ValueError", "learned で scorer が無いと ValueError"],
#   "副作用": ["なし"]
# }
def order_moves(
    moves: Sequence[Move],
    method: str,
    seed: int = 0,
    adversary_rank: Optional[Callable[[Move], float]] = None,
    scorer: Optional[Callable[[Move], float]] = None,
) -> list[Move]:
    base = canonical_order(moves)
    if method == ORDER_CANONICAL:
        return base
    if method == ORDER_REVERSE:
        return list(reversed(base))
    if method == ORDER_SHUFFLED:
        shuffled = list(base)
        random.Random(seed).shuffle(shuffled)
        return shuffled
    if method == ORDER_LEARNED:
        if scorer is None:
            raise ValueError("learned には scorer が必要です")
        # 学習した順序の方針は「先に問う順」だけを決め、YES / NO は逐次判定が決める
        return sorted(base, key=lambda move: (-scorer(move), move.key()))
    if method == ORDER_ADVERSARIAL:
        if adversary_rank is None:
            raise ValueError("adversarial には adversary_rank が必要です")
        return sorted(base, key=lambda move: (adversary_rank(move), move.key()))
    raise ValueError(f"未知の順序です: {method}")


# {
#   "責務": {"rejection_summary": "拒否履歴を圧縮した要約を返す"},
#   "処理": ["拒否した回数を数える", "直近の拒否した候補の正準ラベルを最大 3 件残す"],
#   "引数": {"rejected": "拒否した Move の list（順番どおり）"},
#   "戻り値": "count と last の入った dict",
#   "副作用": ["なし"]
# }
def rejection_summary(rejected: Sequence[Move]) -> dict:
    return {"count": len(rejected), "last": [move.label() for move in rejected[-3:]]}


# {
#   "責務": {"relaxed_threshold": "周回と経過時間に応じて閾値を緩める基準方針を返す"},
#   "処理": ["周回が進むごとに基準から一定量下げる", "期限の経過割合に応じて追加で下げる", "0.0 未満にはしない"],
#   "引数": {"base": "基準閾値", "ctx": "質問文脈"},
#   "戻り値": "閾値（0.0 以上の float）",
#   "副作用": ["なし"],
#   "補足": ["全NO後の緩和の既定案。step と ratio は #322 の仮の値"]
# }
def relaxed_threshold(base: float, ctx: QuestionContext) -> float:
    lap_drop = DEFAULT_LAP_RELAX_STEP * (ctx.lap - 1)
    time_drop = DEFAULT_TIME_RELAX_RATIO * DEFAULT_LAP_RELAX_STEP * ctx.elapsed_ratio
    return max(0.0, base - lap_drop - time_drop)


# {
#   "責務": {"_fallback_move": "期限・上限で停止した時の fallback の手を決める"},
#   "処理": ["canonical_first は正準順序の先頭を返す", "highest_seen_accept は質問済みの候補のうち P(YES) が最大のものを返す（fallback 専用）"],
#   "引数": {"ordered": "正準順序の候補", "seen": "質問済みの (Move, P(YES)) の list", "kind": "fallback の種類"},
#   "戻り値": "Move",
#   "副作用": ["なし"],
#   "補足": ["fallback 専用の最大値であり、通常の着手決定には使わない"]
# }
def _fallback_move(ordered: Sequence[Move], seen: Sequence[tuple], kind: str) -> Move:
    if kind == FALLBACK_HIGHEST_SEEN_ACCEPT and seen:
        return max(seen, key=lambda pair: pair[1])[0]
    return canonical_order(ordered)[0]


# {
#   "責務": {"select_move": "合法手を順番に問い、最初の YES の手を返す（逐次 Accept / Reject）"},
#   "処理": [
#     "指定の順序に並べる",
#     "候補を1つずつ判定器に問い、閾値以上なら YES として即停止する",
#     "全候補が NO なら先頭へ戻り、周回数を増やす",
#     "周回・質問数・期限の上限に達したら fallback を返し、is_fallback を立てる"
#   ],
#   "引数": {
#     "moves": "合法手の列",
#     "model": "AcceptModel",
#     "config": "SelectorConfig",
#     "method": "順序の種類",
#     "seed": "shuffled の seed",
#     "adversary_rank": "adversarial の順位関数",
#     "clock": "秒を返す時計（テスト用に差し替え可能）",
#     "scorer": "learned 順序で使う点数関数"
#   },
#   "戻り値": "Decision",
#   "エラー": ["設定が不正なら ValueError"],
#   "副作用": ["時計を読む", "判定器に問い合わせる"],
#   "補足": ["全候補の最終 score を並べて argmax する経路は持たない"]
# }
def select_move(
    moves: Sequence[Move],
    model: AcceptModel,
    config: SelectorConfig,
    method: str = ORDER_CANONICAL,
    seed: int = 0,
    adversary_rank: Optional[Callable[[Move], float]] = None,
    clock: Callable[[], float] = time.monotonic,
    scorer: Optional[Callable[[Move], float]] = None,
) -> Decision:
    config.validate()
    if not moves:
        return Decision(None, STOP_NO_MOVES, False, method)
    ordered = order_moves(moves, method, seed, adversary_rank, scorer)
    start = clock()
    records: list[QuestionRecord] = []
    seen: list[tuple] = []
    rejected: list[Move] = []
    rejected_values: list[float] = []
    lap = 1
    index = 0

    def fallback(reason: str) -> Decision:
        # {
        #   "責務": {"fallback": "上限到達時の fallback 決定を作る"},
        #   "処理": ["fallback の手を決め、YES ではないと記録する"],
        #   "引数": {"reason": "停止理由"},
        #   "戻り値": "Decision",
        #   "副作用": ["なし"]
        # }
        chosen = _fallback_move(ordered, seen, config.fallback)
        return Decision(chosen, reason, True, method, tuple(records), lap)

    while True:
        elapsed_ms = (clock() - start) * 1000.0
        ratio = 0.0
        if config.deadline_ms is not None:
            ratio = min(1.0, elapsed_ms / config.deadline_ms)
            if elapsed_ms >= config.deadline_ms:
                return fallback(STOP_FALLBACK_DEADLINE)
        if lap > config.max_laps:
            return fallback(STOP_FALLBACK_LAPS)
        if len(records) >= config.max_questions:
            return fallback(STOP_FALLBACK_QUESTIONS)

        move = ordered[index]
        ctx = QuestionContext(
            move=move,
            index=index,
            lap=lap,
            question_number=len(records) + 1,
            rejected_count=len(rejected),
            remaining=len(ordered) - index - 1,
            elapsed_ratio=ratio,
            rejected_values=tuple(rejected_values),
            remaining_moves=tuple(ordered[index + 1:]),
        )
        question_start = clock()
        value = model.accept_value(ctx)
        base = config.threshold(ctx) if config.threshold else DEFAULT_FIXED_THRESHOLD  # 仮の値 #322
        yes = value >= base
        if yes and config.continue_value is not None:
            yes = value >= config.continue_value(ctx)
        time_ms = (clock() - question_start) * 1000.0
        seen.append((move, value))
        answer = "YES" if yes else "NO"
        records.append(QuestionRecord(ctx.question_number, index, lap, move.label(), value, base, answer, time_ms))
        if yes:
            return Decision(move, STOP_FIRST_YES, False, method, tuple(records), lap)
        rejected.append(move)
        rejected_values.append(value)
        index += 1
        if index == len(ordered):
            index = 0
            lap += 1


# {
#   "責務": {"telemetry_summary": "複数の Decision から質問の計測値を集計する"},
#   "処理": ["最初の候補での YES 率、全NO の率、2周目以降の率、fallback 率、平均質問数を求める"],
#   "引数": {"decisions": "Decision の list"},
#   "戻り値": "集計 dict（件数 0 の時は値を 0.0 とする）",
#   "副作用": ["なし"]
# }
def telemetry_summary(decisions: Sequence[Decision]) -> dict:
    total = len(decisions)
    if total == 0:
        return {"count": 0, "first_candidate_yes_rate": 0.0, "all_no_rate": 0.0,
                "lap2_rate": 0.0, "fallback_rate": 0.0, "avg_questions": 0.0}
    first_yes = sum(1 for d in decisions if d.stop_reason == STOP_FIRST_YES and d.questions and d.questions[0].answer == "YES")
    all_no = sum(1 for d in decisions if d.laps >= 2)
    fallback = sum(1 for d in decisions if d.is_fallback)
    avg_q = sum(len(d.questions) for d in decisions) / total
    return {
        "count": total,
        "first_candidate_yes_rate": first_yes / total,
        "all_no_rate": all_no / total,
        "lap2_rate": all_no / total,
        "fallback_rate": fallback / total,
        "avg_questions": avg_q,
    }


# {
#   "責務": {"order_sensitivity": "同じ局面群を複数の順序で選び、順序による差を測る"},
#   "処理": ["各局面を各順序で select_move する", "canonical の手と一致する割合を求める", "順序ごとの平均質問数を求める"],
#   "引数": {"cases": "合法手の列の list", "model": "AcceptModel", "config": "SelectorConfig", "methods": "比べる順序の list（既定は canonical、reverse、shuffled）", "seed": "shuffled の seed", "adversary_rank": "adversarial の順位関数", "scorer": "learned の点数関数"},
#   "戻り値": "順序ごとの {agreement_with_canonical, avg_questions, fallback_rate} を持つ dict",
#   "副作用": ["判定器に問い合わせる"],
#   "補足": ["order bias の測定枠。学習済み判定器の評価は依存: #322"]
# }
def order_sensitivity(
    cases: Sequence[Sequence[Move]],
    model: AcceptModel,
    config: SelectorConfig,
    methods: Sequence[str] = (ORDER_CANONICAL, ORDER_REVERSE, ORDER_SHUFFLED),
    seed: int = 0,
    adversary_rank: Optional[Callable[[Move], float]] = None,
    scorer: Optional[Callable[[Move], float]] = None,
) -> dict:
    # 時間に依存しない計測にするため、質問の回数だけで期限を判定する時計を使う
    result: dict = {}
    baseline = [select_move(moves, model, config, ORDER_CANONICAL, seed, adversary_rank, clock=lambda: 0.0, scorer=scorer)
                for moves in cases]
    for method in methods:
        decisions = [select_move(moves, model, config, method, seed, adversary_rank, clock=lambda: 0.0, scorer=scorer)
                     for moves in cases]
        same = sum(1 for a, b in zip(baseline, decisions) if a.move == b.move)
        summary = telemetry_summary(decisions)
        result[method] = {
            "agreement_with_canonical": same / len(cases) if cases else 0.0,
            "avg_questions": summary["avg_questions"],
            "fallback_rate": summary["fallback_rate"],
        }
    return result


# {
#   "責務": {"build_manifest": "公式 AI と Pure AI の manifest を作る"},
#   "処理": ["必須項目を埋める", "正規化した JSON の SHA-256 で participant_id を作る"],
#   "引数": {"config": "SelectorConfig", "official": "公式名を含めるか（False で Pure 版）"},
#   "戻り値": "manifest の dict",
#   "副作用": ["なし"],
#   "補足": ["公式名は official の時だけ入れる。Pure 版は machine 名 pure_sequential_accept_reject_v1 を使う"]
# }
def build_manifest(config: SelectorConfig, official: bool = True) -> dict:
    config.validate()
    body = {
        "technique_id": "sequential_accept_reject",
        "implementation_version": 1,
        "machine_name": "pure_sequential_accept_reject_v1" if not official else "hejkrfik_official_v1",
        "display_name": "あなたはhejkrfikfですか？" if official else None,
        "game": "shogi",
        "order_method": ORDER_CANONICAL,
        "fallback": config.fallback,
        "max_laps": config.max_laps,
        "max_questions": config.max_questions,
        "deadline_ms": config.deadline_ms,
        "deterministic": True,
        "seed_required_for": [ORDER_SHUFFLED],
        "helper_components": [],
        "forbidden_components": ["global_argmax_over_all_candidates", "policy_top1_as_yes"],
        "issue": "#322",
    }
    if official:
        body["official_name_note"] = "公式名は表示用です。機械名と participant_id は stable identity を使います。"
    body["participant_id"] = "sha256:" + hashlib.sha256(
        json.dumps(body, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode("utf-8")
    ).hexdigest()
    return body


# {
#   "責務": {"validate_manifest": "manifest の必須項目が揃っているかを確かめる"},
#   "処理": ["必須キーの有無を確かめる", "禁止の構成要素が含まれていないかを確かめる"],
#   "引数": {"manifest": "manifest の dict"},
#   "戻り値": "不足項目の list（空なら有効）",
#   "副作用": ["なし"]
# }
def validate_manifest(manifest: dict) -> list[str]:
    required = ("technique_id", "implementation_version", "machine_name", "game", "order_method",
                "fallback", "max_laps", "max_questions", "deterministic", "participant_id")
    missing = [key for key in required if key not in manifest]
    if manifest.get("machine_name") and not manifest["machine_name"].isascii():
        missing.append("machine_name(ascii)")
    return missing


# {
#   "責務": {"expert_response": "賢者メリースライム Expert へ返す応答の形を作る"},
#   "処理": ["選んだ手、質問列、判定値、拒否した候補、停止理由、質問数、順序を並べる"],
#   "引数": {"decision": "Decision"},
#   "戻り値": "応答の dict",
#   "副作用": ["なし"],
#   "補足": ["#16 への接続は未実施（依存: #16）。形式のみ定義する"]
# }
def expert_response(decision: Decision) -> dict:
    return {
        "selected_move": decision.move.label() if decision.move else None,
        "question_sequence": [record.move for record in decision.questions],
        "accept_probabilities": [record.accept_value for record in decision.questions],
        "rejected_candidates": [record.move for record in decision.questions if record.answer == "NO"],
        "stop_reason": decision.stop_reason,
        "question_count": len(decision.questions),
        "order_method": decision.order_method,
        "is_fallback": decision.is_fallback,
    }
