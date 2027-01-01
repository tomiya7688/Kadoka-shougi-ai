#!/usr/bin/env python3
"""ゲーム横断の抽象概念転移 v1 の記録と判定（標準ライブラリのみ）。

ゲーム固有の action head は共有せず、抽象概念（decision concepts）の転移結果だけを記録する。
各転移は、同じ目標を scratch（転移なし）から学習した baseline と比べ、
転移後の得点が baseline より悪い場合を negative transfer として必ず残す。

使い方:
  from concept_transfer import make_record, summarize, write_ledger, read_ledger
  rec = make_record("shougi", "chess", "auxiliary_heads", "risk", 0.52, 0.47)
  print(summarize([rec]))

1件の転移記録は、ゲーム名・方法・概念・baseline 得点・転移得点・action head 共有の有無を持つ。
不正な入力は ValueError を送出する。
"""

# {
#   "責務": "抽象概念の転移記録を作り、baseline との差から positive / neutral / negative を判定する（モジュール全体）",
#   "処理": ["入力を検査して記録を作る", "差分から判定を決める", "negative を含めて集計する", "台帳を JSON Lines で読み書きする"],
#   "引数": "なし（公開関数に引数を渡す）",
#   "戻り値": "なし（モジュールとして import して使う）",
#   "エラー": "不正な入力は ValueError",
#   "補足": ["標準ライブラリのみを使う", "action head の共有は記録の段階で拒否する"]
# }
from __future__ import annotations

import json
import math
from dataclasses import asdict, dataclass
from pathlib import Path

# {
#   "責務": "対象ゲームの識別子を定める",
#   "補足": ["Issue #258 の対象は Shougi / Othello / Mahjong / Chess / Tetris"]
# }
GAMES = ("shougi", "othello", "mahjong", "chess", "tetris")

# {
#   "責務": "転移対象の抽象概念（decision concepts）の識別子を定める",
#   "補足": ["Issue #258 の concept 候補 8 件。action や move は含めない"]
# }
CONCEPTS = (
    "mobility_future_options",
    "tempo_initiative",
    "risk",
    "uncertainty",
    "resource_preservation",
    "irreversible_damage",
    "tactical_forcing",
    "long_term_stability",
)

# {
#   "責務": "転移に使う方法の識別子を定める",
#   "補足": ["Issue #258 の方法候補 4 件。distillation は #292 の抽象 head 蒸留に対応する"]
# }
METHODS = (
    "auxiliary_heads",
    "contrastive_representation",
    "shared_latent_game_heads",
    "distillation",
)

# {
#   "責務": "positive と negative を分ける既定の差（得点の差の絶対値）を定める",
#   "補足": [
#     "得点は 0 以上 1 以下の勝率相当の値を想定する",
#     "0.02 は 2 ポイントの差を有意な差として扱う既定値",
#     "実測の揺らぎに合わせた見直しは評価ベンチマーク #214 の結果を待つ（依存: #214）"
#   ]
# }
DEFAULT_MARGIN = 0.02

VERDICTS = ("positive", "neutral", "negative")


# {
#   "責務": "1件の転移記録を表し、JSON 化と台帳への保存に使う",
#   "処理": ["判定結果と差分を保持する", "dict に変換する"],
#   "フィールド": {
#     "source_game": "転移元ゲーム（GAMES の値）",
#     "target_game": "転移先ゲーム（GAMES の値、転移元と異なる）",
#     "method": "転移方法（METHODS の値）",
#     "concept": "抽象概念（CONCEPTS の値）",
#     "scratch_score": "転移なしの baseline 得点（0 以上 1 以下）",
#     "transfer_score": "転移後の得点（0 以上 1 以下）",
#     "delta": "transfer_score から scratch_score を引いた差",
#     "verdict": "positive / neutral / negative のいずれか",
#     "action_head_shared": "action head を共有したかどうか（常に False）"
#   },
#   "副作用": "なし",
#   "エラー": "make_record が ValueError を送出する場合は作られない",
#   "補足": ["negative は台帳から除外せず、summarize で必ず集計する"]
# }
@dataclass(frozen=True)
class TransferRecord:
    source_game: str
    target_game: str
    method: str
    concept: str
    scratch_score: float
    transfer_score: float
    delta: float
    verdict: str
    action_head_shared: bool = False

    # {
    #   "責務": "記録を JSON に変換できる dict にする",
    #   "処理": ["dataclass の全フィールドを dict に写す"],
    #   "戻り値": "フィールド名をキーとする dict"
    # }
    def to_dict(self) -> dict:
        return asdict(self)


# {
#   "責務": "差分から判定（positive / neutral / negative）を決める",
#   "処理": ["差分が margin 以上なら positive", "差分が -margin 以下なら negative", "それ以外は neutral"],
#   "引数": {
#     "delta": "転移得点から baseline 得点を引いた差（有限の数）",
#     "margin": "判定の幅（0 以上の有限の数）"
#   },
#   "戻り値": "VERDICTS のいずれかの文字列",
#   "エラー": "delta や margin が有限の数でない、または margin が負なら ValueError",
#   "補足": ["境界ちょうどの差は、強い判定（positive / negative）に入れる"]
# }
def judge(delta: float, margin: float = DEFAULT_MARGIN) -> str:
    if not math.isfinite(delta) or not math.isfinite(margin) or margin < 0:
        raise ValueError("delta と margin は有限の数で、margin は 0 以上である必要があります")
    if delta >= margin:
        return "positive"
    if delta <= -margin:
        return "negative"
    return "neutral"


# {
#   "責務": "入力を検査して1件の転移記録を作る",
#   "処理": [
#     "ゲーム・方法・概念の識別子を検査する",
#     "転移元と転移先が異なることを確かめる",
#     "得点が 0 以上 1 以下の有限の数か確かめる",
#     "action head の共有が無いことを確かめる",
#     "差分から判定を決める"
#   ],
#   "引数": {
#     "source_game": "転移元ゲーム（GAMES の値）",
#     "target_game": "転移先ゲーム（GAMES の値）",
#     "method": "転移方法（METHODS の値）",
#     "concept": "抽象概念（CONCEPTS の値）",
#     "scratch_score": "転移なしの baseline 得点",
#     "transfer_score": "転移後の得点",
#     "margin": "判定の幅（既定値は DEFAULT_MARGIN）",
#     "action_head_shared": "action head を共有したかどうか（True は拒否する）"
#   },
#   "戻り値": "TransferRecord",
#   "エラー": "検査に通らない入力は ValueError",
#   "副作用": "なし"
# }
def make_record(
    source_game: str,
    target_game: str,
    method: str,
    concept: str,
    scratch_score: float,
    transfer_score: float,
    margin: float = DEFAULT_MARGIN,
    action_head_shared: bool = False,
) -> TransferRecord:
    if source_game not in GAMES:
        raise ValueError(f"未知の転移元ゲームです: {source_game}")
    if target_game not in GAMES:
        raise ValueError(f"未知の転移先ゲームです: {target_game}")
    if source_game == target_game:
        raise ValueError("転移元と転移先は別のゲームである必要があります")
    if method not in METHODS:
        raise ValueError(f"未知の転移方法です: {method}")
    if concept not in CONCEPTS:
        raise ValueError(f"未知の抽象概念です: {concept}")
    for name, value in (("scratch_score", scratch_score), ("transfer_score", transfer_score)):
        if not isinstance(value, (int, float)) or isinstance(value, bool):
            raise ValueError(f"{name} は数である必要があります")
        if not math.isfinite(value) or value < 0 or value > 1:
            raise ValueError(f"{name} は 0 以上 1 以下である必要があります")
    if action_head_shared:
        raise ValueError("action head の共有は対象外です（抽象概念だけを転移します）")
    delta = float(transfer_score) - float(scratch_score)
    return TransferRecord(
        source_game=source_game,
        target_game=target_game,
        method=method,
        concept=concept,
        scratch_score=float(scratch_score),
        transfer_score=float(transfer_score),
        delta=delta,
        verdict=judge(delta, margin),
        action_head_shared=False,
    )


# {
#   "責務": "転移記録の一覧から判定ごとの件数と negative transfer の一覧を作る",
#   "処理": [
#     "判定ごとの件数を数える",
#     "概念ごとの negative の件数を数える",
#     "negative の記録を省略せず全件そのまま残す"
#   ],
#   "引数": "records: TransferRecord の list",
#   "戻り値": {
#     "n_records": "記録の件数",
#     "counts": "判定名から件数への dict（VERDICTS の全キーを持つ）",
#     "negative_by_concept": "概念名から negative の件数への dict（CONCEPTS の全キーを持つ）",
#     "negative_transfers": "negative の記録の dict の list"
#   },
#   "エラー": "TransferRecord 以外が含まれる場合は ValueError",
#   "副作用": "なし"
# }
def summarize(records: list[TransferRecord]) -> dict:
    counts = {verdict: 0 for verdict in VERDICTS}
    negative_by_concept = {concept: 0 for concept in CONCEPTS}
    negatives: list[dict] = []
    for rec in records:
        if not isinstance(rec, TransferRecord):
            raise ValueError("records には TransferRecord だけを入れてください")
        counts[rec.verdict] += 1
        if rec.verdict == "negative":
            negative_by_concept[rec.concept] += 1
            negatives.append(rec.to_dict())
    return {
        "n_records": len(records),
        "counts": counts,
        "negative_by_concept": negative_by_concept,
        "negative_transfers": negatives,
    }


# {
#   "責務": "転移記録の台帳を JSON Lines で書き出す",
#   "処理": ["各記録を 1 行の JSON にして書く", "既存の内容は上書きする"],
#   "引数": {
#     "path": "書き出し先のファイルパス",
#     "records": "TransferRecord の list"
#   },
#   "戻り値": "なし",
#   "副作用": "path のファイルを作るか上書きする",
#   "エラー": "TransferRecord 以外が含まれる場合は ValueError"
# }
def write_ledger(path: Path, records: list[TransferRecord]) -> None:
    lines = []
    for rec in records:
        if not isinstance(rec, TransferRecord):
            raise ValueError("records には TransferRecord だけを入れてください")
        lines.append(json.dumps(rec.to_dict(), ensure_ascii=False, sort_keys=True))
    Path(path).write_text("".join(line + "\n" for line in lines), encoding="utf-8")


# {
#   "責務": "JSON Lines の台帳を読み、転移記録の list に戻す",
#   "処理": [
#     "空行を飛ばす",
#     "各行を make_record で検査し直す",
#     "保存されていた判定と再計算した判定が違えば拒否する"
#   ],
#   "引数": {
#     "path": "読み込むファイルのパス",
#     "margin": "判定の幅（書き出した時と同じ値を指定する）"
#   },
#   "戻り値": "TransferRecord の list",
#   "副作用": "ファイルを読む",
#   "エラー": "不正な行、欠けたフィールド、判定の不一致は ValueError"
# }
def read_ledger(path: Path, margin: float = DEFAULT_MARGIN) -> list[TransferRecord]:
    records: list[TransferRecord] = []
    for line_no, line in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), start=1):
        if not line.strip():
            continue
        try:
            data = json.loads(line)
            rec = make_record(
                source_game=data["source_game"],
                target_game=data["target_game"],
                method=data["method"],
                concept=data["concept"],
                scratch_score=data["scratch_score"],
                transfer_score=data["transfer_score"],
                margin=margin,
                action_head_shared=data["action_head_shared"],
            )
        except (json.JSONDecodeError, KeyError, TypeError) as exc:
            raise ValueError(f"台帳の {line_no} 行目を読めません: {exc}") from exc
        if rec.verdict != data.get("verdict"):
            raise ValueError(f"台帳の {line_no} 行目の判定が再計算と一致しません")
        records.append(rec)
    return records
