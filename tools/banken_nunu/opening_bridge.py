#!/usr/bin/env python3
"""番犬ヌーヌーの OpeningProvider adapter と C++ bridge の骨組み（標準ライブラリのみ、#202 の分割 2）。

定跡の行（局面の識別子・SFEN・USI・信頼度・重み）を TSV に直し、C++ の `kadoka_banken_nunu_bridge opening` を
呼んで、局面の識別子ごとの定跡候補を受け取ります。合法手の検査（USI が SFEN の局面で合法か）は C++ 側の仕事で、
この Python 側では行わず、C++ 側の失敗（終了コード 1）を例外にして返します。
定跡の信頼度と重みは、リーグ対局の結果から `tune_entries` で更新できます（数値は自動調整の入口）。
"""

from __future__ import annotations

import math
import subprocess
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

# TSV の区切りと、1 行に入れてはいけない文字。
_SEPARATOR = "\t"
_FORBIDDEN_CHARS = ("\t", "\n", "\r")

# bridge 1 回の呼び出しの待ち時間（秒）。固まった C++ 側で Python を止めないための上限。
BRIDGE_TIMEOUT_SECONDS = 30.0  # 仮の値: #202（実測後に定義）


# C++ bridge の失敗を表す例外（終了コード・出力の不整合など）。
# {
#   "責務": {"OpeningBridgeError": "bridge の失敗（終了コード 1・出力の行数の不一致など）を呼び出し側へ伝える"},
#   "補足": ["標準の RuntimeError を継承し、呼び出し側が個別に捕まえられるようにする"]
# }
class OpeningBridgeError(RuntimeError):
    pass


# 定跡 1 行。局面の識別子・SFEN・USI・信頼度・重みを保持する、不変の値。
# {
#   "責務": {"OpeningBookEntry": "定跡の行を 1 つ表し、TSV の 1 行へ直せる値を保持する"},
#   "フィールド": {
#     "position_id": "局面の識別子（空でなく、タブと改行を含まない）",
#     "sfen": "局面の SFEN（空でなく、タブと改行を含まない）",
#     "usi": "着手の USI（空でなく、タブと改行を含まない。合法性は C++ 側で検査する）",
#     "confidence": "信頼度（0 以上 1 以下の有限値）",
#     "weight": "重み（0 以上の有限値）"
#   },
#   "エラー": {"ValueError": "識別子が空、禁止文字を含む、信頼度や重みが範囲外の時"}
# }
@dataclass(frozen=True)
class OpeningBookEntry:
    position_id: str
    sfen: str
    usi: str
    confidence: float
    weight: float

    # {
    #   "責務": {"__post_init__": "行の各項目を検査する"},
    #   "処理": ["文字列の項目が空でないこと、禁止文字を含まないことを検査する", "信頼度が 0 以上 1 以下の有限値か検査する", "重みが 0 以上の有限値か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        for name, value in (("position_id", self.position_id), ("sfen", self.sfen), ("usi", self.usi)):
            _check_field(name, value)
        if not (math.isfinite(self.confidence) and 0.0 <= self.confidence <= 1.0):
            raise ValueError("confidence は 0 以上 1 以下の有限値が必要です")
        if not (math.isfinite(self.weight) and self.weight >= 0.0):
            raise ValueError("weight は 0 以上の有限値が必要です")


# 候補 1 つ分の bridge の応答。C++ の出力の 1 行（usi・信頼度・重み）に対応する。
# {
#   "責務": {"OpeningCandidateRow": "bridge が返した定跡候補 1 つ（着手・信頼度・重み）を保持する"},
#   "フィールド": {"usi": "候補の着手", "confidence": "信頼度", "weight": "重み"}
# }
@dataclass(frozen=True)
class OpeningCandidateRow:
    usi: str
    confidence: float
    weight: float


# 定跡の信頼度と重みを、リーグ対局の結果から更新する設定。数値の自動調整の入口（#202）。
# {
#   "責務": {"OpeningTuningConfig": "信頼度を平滑化する事前分布（想定の勝ち数と対局数）を保持する"},
#   "フィールド": {
#     "prior_wins": "事前分布の想定の勝ち数（0 以上で prior_games 以下）",
#     "prior_games": "事前分布の想定の対局数（0 より大きい）"
#   },
#   "エラー": {"ValueError": "事前分布が範囲外の時"},
#   "補足": ["既定値は仮の値（#202）。リーグ対局を繰り返すと tune_entries で更新する"]
# }
@dataclass(frozen=True)
class OpeningTuningConfig:
    prior_wins: float = 1.0  # 仮の値: #202（実測後に定義）
    prior_games: float = 2.0  # 仮の値: #202（実測後に定義）

    # {
    #   "責務": {"__post_init__": "事前分布が範囲内で、信頼度が 0 から 1 に収まることを検査する"},
    #   "処理": ["prior_games が 0 より大きいか検査する", "0 <= prior_wins <= prior_games か検査する"],
    #   "エラー": {"ValueError": "検査に違反した時"}
    # }
    def __post_init__(self) -> None:
        if not (math.isfinite(self.prior_games) and self.prior_games > 0.0):
            raise ValueError("prior_games は 0 より大きい有限値が必要です")
        if not (math.isfinite(self.prior_wins) and 0.0 <= self.prior_wins <= self.prior_games):
            raise ValueError("prior_wins は 0 以上 prior_games 以下の有限値が必要です")


# 禁止文字と空文字を検査する。
# {
#   "責務": {"_check_field": "TSV の 1 項目として安全な文字列か検査する"},
#   "引数": {"name": "項目名（エラー文に使う）", "value": "検査する文字列"},
#   "戻り値": {"None": "検査に通った時は何も返さない"},
#   "エラー": {"ValueError": "空、または禁止文字（タブ・改行）を含む時"}
# }
def _check_field(name: str, value: str) -> None:
    # 空の項目は TSV の列を壊すので拒否する
    if not value:
        raise ValueError(f"{name} が空です")
    # タブと改行は TSV の区切りを壊すので拒否する
    if any(ch in value for ch in _FORBIDDEN_CHARS):
        raise ValueError(f"{name} にタブまたは改行は使えません")


# 定跡の行の列を、C++ bridge が読む TSV の本文へ直す。
# {
#   "責務": {"book_to_tsv": "定跡の行を、局面の識別子と USI の順に並べた TSV の文字列へ直す"},
#   "処理": ["同じ（局面の識別子, USI）の組が無いか検査する", "識別子と USI の順に並べる", "信頼度と重みを小数 6 桁で書く"],
#   "引数": {"entries": "定跡の行の列"},
#   "戻り値": {"tsv": "行を改行で終えた TSV の文字列（行が無ければ空文字列）"},
#   "エラー": {"ValueError": "同じ（局面の識別子, USI）の組が 2 回以上ある時"},
#   "補足": ["同じ組の登録を C++ 側の置き換えに任せず、データの誤りとして拒否する"]
# }
def book_to_tsv(entries: Sequence[OpeningBookEntry]) -> str:
    keys = [(entry.position_id, entry.usi) for entry in entries]
    if len(set(keys)) != len(keys):
        raise ValueError("同じ（局面の識別子, USI）の組が重複しています")
    lines = []
    for entry in sorted(entries, key=lambda e: (e.position_id, e.usi)):
        lines.append(
            _SEPARATOR.join(
                [entry.position_id, entry.sfen, entry.usi, f"{entry.confidence:.6f}", f"{entry.weight:.6f}"]
            )
        )
    return "".join(line + "\n" for line in lines)


# リーグ対局の結果から、定跡の行の信頼度と重みを更新する。数値の自動調整の入口（#202）。
# {
#   "責務": {"tune_entries": "各行の（勝ち数, 対局数）から、信頼度を平滑化した値と重みを求め直した行の列を返す"},
#   "処理": [
#     "結果が無い行は対局数 0・勝ち数 0 として扱う",
#     "信頼度を (勝ち数 + prior_wins) / (対局数 + prior_games) で求める",
#     "重みを 対局数 + prior_games で求める（一度も指されていない行も 0 にしない）"
#   ],
#   "引数": {
#     "entries": "更新前の定跡の行の列",
#     "results": "（局面の識別子, USI）から（勝ち数, 対局数）への対応",
#     "config": "事前分布の設定"
#   },
#   "戻り値": {"tuned": "更新後の定跡の行の列（入力と同じ順序）"},
#   "副作用": ["入力の行は変えない（新しい行を返す）"],
#   "エラー": {"ValueError": "勝ち数が負、対局数が負、または勝ち数が対局数を超える時"}
# }
def tune_entries(
    entries: Sequence[OpeningBookEntry],
    results: Mapping[tuple[str, str], tuple[int, int]],
    config: OpeningTuningConfig,
) -> list[OpeningBookEntry]:
    tuned = []
    for entry in entries:
        wins, games = results.get((entry.position_id, entry.usi), (0, 0))
        if wins < 0 or games < 0 or wins > games:
            raise ValueError(f"結果が不正です: {entry.position_id} {entry.usi} wins={wins} games={games}")
        confidence = (wins + config.prior_wins) / (games + config.prior_games)
        weight = games + config.prior_games
        tuned.append(
            OpeningBookEntry(
                position_id=entry.position_id,
                sfen=entry.sfen,
                usi=entry.usi,
                confidence=min(1.0, max(0.0, confidence)),
                weight=weight,
            )
        )
    return tuned


# C++ bridge `kadoka_banken_nunu_bridge opening` を呼び、局面の識別子ごとの定跡候補を得る。
# OpeningProvider の adapter。`name` と `candidates` は OpeningProvider（tools/opening_provider）と同じ形。
# {
#   "責務": {"OpeningBridge": "定跡の TSV を書き、bridge の標準入出力で局面ごとの定跡候補を受け取る"},
#   "処理": ["定跡を TSV へ直して book_path に書く", "局面の識別子を 1 行ずつ標準入力へ渡す", "候補の行と END の列を局面ごとに読む"],
#   "フィールド": {
#     "command": "bridge の実行コマンド（例: 実行ファイルのパス。Python のテストでは [python, 試験用スクリプト]）",
#     "book_path": "TSV を書く先のパス",
#     "timeout_seconds": "bridge 1 回の呼び出しの待ち時間の上限（秒）"
#   },
#   "補足": ["bridge の実装（bridge/ の C++ 側）は未実装（#202 の分割 2 の残り）"]
# }
class OpeningBridge:
    # {
    #   "責務": {"__init__": "bridge の実行コマンドと定跡 TSV の保存先を保持する"},
    #   "引数": {"command": "bridge の実行コマンドの列（空でないこと）", "book_path": "TSV の保存先"},
    #   "エラー": {"ValueError": "command が空の時"}
    # }
    def __init__(self, command: Sequence[str], book_path: str, timeout_seconds: float = BRIDGE_TIMEOUT_SECONDS) -> None:
        if not command:
            raise ValueError("command が空です")
        self.command = tuple(command)
        self.book_path = book_path
        self.timeout_seconds = timeout_seconds

    # {
    #   "責務": {"name": "供給源の表示名を返す（OpeningProvider と同じ形）"},
    #   "戻り値": {"name": "\"banken_nunu_bridge\""}
    # }
    def name(self) -> str:
        return "banken_nunu_bridge"

    # {
    #   "責務": {"write_book": "定跡の行を TSV にして book_path へ書く"},
    #   "処理": ["book_to_tsv で本文を作る", "book_path へ UTF-8 で書く"],
    #   "引数": {"entries": "定跡の行の列"},
    #   "戻り値": {"None": "書けた時は何も返さない"},
    #   "副作用": ["book_path のファイルを上書きする"],
    #   "エラー": {"ValueError": "book_to_tsv の検査に違反した時"}
    # }
    def write_book(self, entries: Sequence[OpeningBookEntry]) -> None:
        text = book_to_tsv(entries)
        with open(self.book_path, "w", encoding="utf-8") as handle:
            handle.write(text)

    # {
    #   "責務": {"candidates": "局面の識別子ごとに、bridge から定跡候補を受け取る"},
    #   "処理": [
    #     "局面の識別子を検査する（空でなく、禁止文字を含まない）",
    #     "bridge を `opening <book_path>` で呼び、識別子を 1 行ずつ標準入力へ渡す",
    #     "終了コードが 0 以外なら失敗にする",
    #     "識別子 1 つごとに、候補の行を END まで読む"
    #   ],
    #   "引数": {"position_ids": "局面の識別子の列"},
    #   "戻り値": {"result": "局面の識別子から候補の列への対応（候補が無い局面は空の列）"},
    #   "副作用": ["bridge の子プロセスを 1 回起動する"],
    #   "エラー": {
    #     "ValueError": "局面の識別子が空、または禁止文字を含む時",
    #     "OpeningBridgeError": "終了コードが 0 以外、または END の数が識別子の数と一致しない時",
    #     "OSError": "command の実行に失敗した時（実行ファイルが無いなど）"
    #   }
    # }
    def candidates(self, position_ids: Sequence[str]) -> dict[str, list[OpeningCandidateRow]]:
        for position_id in position_ids:
            _check_field("position_id", position_id)
        stdin_text = "".join(position_id + "\n" for position_id in position_ids)
        completed = subprocess.run(
            [*self.command, "opening", self.book_path],
            input=stdin_text,
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=self.timeout_seconds,
            check=False,
        )
        if completed.returncode != 0:
            detail = completed.stderr.strip().splitlines()[-1:] if completed.stderr.strip() else [""]
            raise OpeningBridgeError(f"bridge が終了コード {completed.returncode} で失敗しました: {detail[0]}")
        return _parse_blocks(position_ids, completed.stdout)


# 定跡の候補から合法手のうち最も良い 1 手を選ぶ MoveSource（ROUTE 用の OpeningPolicy、#202 の分割 2・7）。
# {
#   "責務": {"OpeningPolicySource": "OpeningProvider（OpeningBridge など）の候補を MoveSource の形に直し、ROUTE の定跡として使う"},
#   "処理": ["候補を供給源から局面 1 つぶん取る", "合法手に含まれる候補だけを残す", "重みの大きい順、同点は信頼度の大きい順、なお同点は USI の昇順で 1 手選ぶ"],
#   "フィールド": {"provider": "candidates(position_ids) を持つ供給源（OpeningBridge など）"},
#   "補足": [
#     "候補が無い・合法な候補が無い時は None を返し、choose_move が専門モデルへ回す",
#     "選び方の重みは tune_entries で更新される（数値の自動調整の入口）",
#     "呼び出しごとに供給源を 1 回呼ぶ（キャッシュは未実装）"
#   ]
# }
class OpeningPolicySource:
    # {
    #   "責務": {"__init__": "候補の供給源を保持する"},
    #   "引数": {"provider": "candidates(position_ids) を持つ供給源"}
    # }
    def __init__(self, provider) -> None:
        self.provider = provider

    # {
    #   "責務": {"select_move": "局面の定跡候補から、合法手のうち最良の 1 手を選ぶ"},
    #   "処理": ["供給源から局面の候補を 1 つぶん取る（識別子が不正なら供給源が ValueError にする）", "合法手に含まれる候補だけを残す", "(-重み, -信頼度, USI) が最小の候補を選ぶ"],
    #   "引数": {"position_id": "局面の識別子", "legal_moves": "合法手の列"},
    #   "戻り値": {"move": "選んだ定跡の手。合法な候補が無ければ None"},
    #   "副作用": ["供給源（bridge の子プロセスなど）を 1 回呼ぶ"],
    #   "エラー": {"OpeningBridgeError": "供給源（bridge）が失敗した時"}
    # }
    def select_move(self, position_id: str, legal_moves: Sequence[str]) -> str | None:
        legal = frozenset(legal_moves)
        rows = self.provider.candidates([position_id]).get(position_id, [])
        usable = [row for row in rows if row.usi in legal]
        if not usable:
            return None
        best = min(usable, key=lambda row: (-row.weight, -row.confidence, row.usi))
        return best.usi


# bridge の標準出力を、局面の識別子ごとの候補の列へ直す。
# {
#   "責務": {"_parse_blocks": "候補の行と END の列を、局面の識別子の順に切り分ける"},
#   "処理": ["行を左から読み、END で 1 局面分を閉じる", "候補の行は usi・信頼度・重みの 3 項目として読む", "END の数が局面の数と違えば失敗にする"],
#   "引数": {"position_ids": "問い合わせた局面の識別子の列", "stdout": "bridge の標準出力の全文"},
#   "戻り値": {"result": "局面の識別子から候補の列への対応"},
#   "エラー": {"OpeningBridgeError": "項目数が 3 でない、数値が読めない、END の数が一致しない時"}
# }
def _parse_blocks(position_ids: Sequence[str], stdout: str) -> dict[str, list[OpeningCandidateRow]]:
    blocks: list[list[OpeningCandidateRow]] = [[]]
    for line in stdout.splitlines():
        if line == "END":
            blocks.append([])
            continue
        fields = line.split(_SEPARATOR)
        if len(fields) != 3:
            raise OpeningBridgeError(f"候補の行の項目数が 3 ではありません: {line!r}")
        try:
            confidence = float(fields[1])
            weight = float(fields[2])
        except ValueError as exc:
            raise OpeningBridgeError(f"候補の数値を読めません: {line!r}") from exc
        blocks[-1].append(OpeningCandidateRow(usi=fields[0], confidence=confidence, weight=weight))
    # 最後の空の区切りは END で閉じていない余りなので、END の数と局面の数の一致を見る
    if blocks[-1]:
        raise OpeningBridgeError("END で閉じていない候補の行があります")
    if len(blocks) - 1 != len(position_ids):
        raise OpeningBridgeError(f"END の数 {len(blocks) - 1} が局面の数 {len(position_ids)} と一致しません")
    result: dict[str, list[OpeningCandidateRow]] = {}
    for position_id, block in zip(position_ids, blocks):
        result[position_id] = block
    return result
