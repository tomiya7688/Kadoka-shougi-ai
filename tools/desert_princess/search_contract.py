#!/usr/bin/env python3
"""砂漠のおてんば姫の探索の入出力契約と、候補手の選択を行う純粋ロジック。局面の生成・探索の実行・学習は起動しない（#304）。"""

from __future__ import annotations

from dataclasses import dataclass, field

# 停止理由の値。取消・終局・候補無し・予算切れ・通常完了のいずれか1つを返す。
STOP_CANCELLED = "cancelled"
STOP_TERMINAL = "terminal"
STOP_NO_CANDIDATES = "no_candidates"
STOP_BUDGET_EXHAUSTED = "budget_exhausted"
STOP_COMPLETED = "completed"

# 手番の値。先手（sente）と後手（gote）のどちらか。
SIDES = ("sente", "gote")


# {
#   "責務": {"SearchContractError": "探索の入力が契約に反するとき、利用者へ示す失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"SearchContractError": "予算・seed・version・候補・手番が不正なとき送出される"}
# }
class SearchContractError(Exception):
    pass


# {
#   "責務": {"_is_int": "値が bool を除く整数かを判定する"},
#   "処理": ["bool を除外してから int か検査する"],
#   "引数": {"value": "検査する値"},
#   "戻り値": {"is_int": "bool を除く整数なら True"},
#   "補足": ["bool は int の下位型なので、先に除外する"]
# }
def _is_int(value: object) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


# {
#   "責務": {"SearchBudget": "1回の探索に許す計算量の上限を表す（時間ではなくノード数で固定し、再現性を保つ）"},
#   "処理": ["max_nodes を検査する"],
#   "フィールド": {"max_nodes": "探索で評価してよいノード数の上限（1 以上の整数）。初期値は設定で与え、ここには既定値を置かない（#304）"},
#   "副作用": ["なし"],
#   "エラー": {"SearchContractError": "max_nodes が 1 以上の整数でないとき"},
#   "補足": ["時間制限は実行環境で揺れるため、この契約には含めない。時間の上限は呼び出し側の別の仕組みで扱う"]
# }
@dataclass(frozen=True)
class SearchBudget:
    max_nodes: int

    def __post_init__(self) -> None:
        if not _is_int(self.max_nodes) or self.max_nodes < 1:
            raise SearchContractError("max_nodes は 1 以上の整数で指定してください")


# {
#   "責務": {"SearchInput": "探索1回分の入力（予算・seed・version・手番）を表す"},
#   "処理": ["budget・seed・version・side を検査する"],
#   "フィールド": {
#     "budget": "探索の計算量の上限（SearchBudget）",
#     "seed": "乱数の種（0 以上の整数）。同じ seed と入力には同じ結果を返すために使う",
#     "version": "探索の版を示す文字列（空でない）。結果の trace に残す",
#     "side": "手番（sente または gote）"
#   },
#   "副作用": ["なし"],
#   "エラー": {"SearchContractError": "budget・seed・version・side が契約に反するとき"}
# }
@dataclass(frozen=True)
class SearchInput:
    budget: SearchBudget
    seed: int
    version: str
    side: str

    def __post_init__(self) -> None:
        if not isinstance(self.budget, SearchBudget):
            raise SearchContractError("budget は SearchBudget で指定してください")
        if not _is_int(self.seed) or self.seed < 0:
            raise SearchContractError("seed は 0 以上の整数で指定してください")
        if not isinstance(self.version, str) or not self.version:
            raise SearchContractError("version は空でない文字列で指定してください")
        if self.side not in SIDES:
            raise SearchContractError("side は sente または gote で指定してください")


# {
#   "責務": {"SearchResult": "探索1回分の結果（選んだ手・停止理由・固有 trace）を表す"},
#   "処理": ["停止理由が既知の値か検査する", "選んだ手と停止理由の組み合わせを検査する"],
#   "フィールド": {
#     "move": "選んだ手（文字列）。取消・終局・候補無しのときは None",
#     "stop_reason": "停止理由（STOP_* のいずれか）",
#     "trace": "探索の固有 trace。version・side・候補（手と点数の組）を持つ辞書"
#   },
#   "副作用": ["なし"],
#   "エラー": {"SearchContractError": "停止理由が未知、または手と停止理由の組み合わせが矛盾するとき"},
#   "補足": ["trace の候補は入力の順序のまま保持し、同じ入力には同じ trace を返す"]
# }
@dataclass(frozen=True)
class SearchResult:
    move: str | None
    stop_reason: str
    trace: dict = field(default_factory=dict)

    def __post_init__(self) -> None:
        known = (STOP_CANCELLED, STOP_TERMINAL, STOP_NO_CANDIDATES, STOP_BUDGET_EXHAUSTED, STOP_COMPLETED)
        if self.stop_reason not in known:
            raise SearchContractError(f"未知の停止理由です: {self.stop_reason}")
        has_move = self.move is not None
        needs_move = self.stop_reason in (STOP_BUDGET_EXHAUSTED, STOP_COMPLETED)
        if has_move != needs_move:
            raise SearchContractError("手は、予算切れまたは通常完了のときだけ指定してください")


# {
#   "責務": {"select_move": "探索の入力と評価済みの候補から、1つの手と停止理由を決める純粋な選択を行う"},
#   "処理": [
#     "探索の入力を検査し、候補の手と点数を検査する",
#     "取消なら取消、終局なら終局として、手を返さずに止める",
#     "候補が無ければ候補無しとして止める",
#     "点数が最も大きい手を選ぶ（点数は手番側から見た値。同点は入力の順序で先のものを選ぶ）",
#     "予算切れなら予算切れ、それ以外は通常完了として停止理由を決める"
#   ],
#   "引数": {
#     "search_input": "探索の入力（SearchInput）",
#     "candidates": "評価済みの候補。（手の文字列, 点数の整数）の並び。点数は手番側から見た値",
#     "terminal": "局面が終局なら True",
#     "cancelled": "呼び出し側が取消を要求していれば True",
#     "budget_exhausted": "予算を使い切っていれば True"
#   },
#   "戻り値": {"result": "SearchResult（move・stop_reason・trace）"},
#   "副作用": ["なし。局面の生成・探索・対局は行わない"],
#   "エラー": {"SearchContractError": "候補の手が空文字・重複、点数が整数でない、または引数の型が不正なとき"},
#   "補足": [
#     "優先順位は 取消 > 終局 > 候補無し > 予算切れ > 通常完了 とする",
#     "点数を手番側から見た値に統一するため、先手と後手で選び方は変えない（先後反転の試験で確認する）",
#     "予算切れで候補があるときの扱い（評価済みの最善を採るか）は仕様不足として設計書に記録する（#304）"
#   ]
# }
def select_move(
    search_input: SearchInput,
    candidates: list[tuple[str, int]],
    terminal: bool,
    cancelled: bool,
    budget_exhausted: bool,
) -> SearchResult:
    if not isinstance(search_input, SearchInput):
        raise SearchContractError("search_input は SearchInput で指定してください")
    if not isinstance(candidates, list):
        raise SearchContractError("candidates は list で指定してください")
    seen: set[str] = set()
    for item in candidates:
        if not isinstance(item, tuple) or len(item) != 2:
            raise SearchContractError("候補は（手, 点数）の組で指定してください")
        move, score = item
        if not isinstance(move, str) or not move:
            raise SearchContractError("候補の手は空でない文字列で指定してください")
        if move in seen:
            raise SearchContractError(f"候補の手が重複しています: {move}")
        if not _is_int(score):
            raise SearchContractError(f"候補 {move} の点数は整数で指定してください")
        seen.add(move)

    trace = {
        "version": search_input.version,
        "side": search_input.side,
        "candidates": [{"move": move, "score": score} for move, score in candidates],
    }
    if cancelled:
        return SearchResult(None, STOP_CANCELLED, trace)
    if terminal:
        return SearchResult(None, STOP_TERMINAL, trace)
    if not candidates:
        return SearchResult(None, STOP_NO_CANDIDATES, trace)

    # 点数が最大の手を選ぶ。max は同点のとき先に現れた要素を返すので、入力の順序で決まる。
    best_move, _ = max(candidates, key=lambda item: item[1])
    stop_reason = STOP_BUDGET_EXHAUSTED if budget_exhausted else STOP_COMPLETED
    return SearchResult(best_move, stop_reason, trace)
