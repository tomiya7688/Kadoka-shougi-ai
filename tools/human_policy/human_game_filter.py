#!/usr/bin/env python3
"""人間同士の対局記録だけを残し、HumanGame の形（プレイヤー識別子なし）へ変換する。"""

from __future__ import annotations

import hashlib
import re
from datetime import date
from typing import Any, Iterable

# 日付は年月の粒度（date_bucket）だけを残す。日の粒度は残さない。
DATE_PATTERN = re.compile(r"^(\d{4})-(\d{2})-(\d{2})$")
# 結果は既知の値だけを受け付ける。未知の値は教師として扱わない。
RESULTS = ("sente_win", "gote_win", "draw")
# 除外理由。呼び出し側が件数を集計できるよう、固定の文字列を使う。
REJECT_REASONS = (
    "bot_or_ai_player",
    "bot_flag_unknown",
    "no_moves",
    "invalid_result",
    "invalid_date",
    "missing_source",
)


# {
#   "責務": {"filter_human_games": "source の対局記録から、人間同士で指された対局だけを HumanGame の形にして返す"},
#   "処理": ["入力の必須項目と bot 判定を検査する", "人間同士と確認できた対局だけを残す", "プレイヤー識別子を含めず、game_id は SHA-256 のハッシュにする", "日付を年月の date_bucket にする"],
#   "引数": {"records": "source 由来の対局記録（dict）の反復可能オブジェクト"},
#   "戻り値": {"kept": "HumanGame の形の dict の一覧", "rejected": "除外理由ごとの件数の dict"},
#   "副作用": {},
#   "エラー": {},
#   "補足": ["bot 判定が無い（None）記録は、人間と確認できないため除外する", "rating が無い（None）記録は残し、Lv 境界の決定は後続の作業に任せる"]
# }
def filter_human_games(records: Iterable[dict[str, Any]]) -> tuple[list[dict[str, Any]], dict[str, int]]:
    # 除外理由ごとの件数を0で初期化する
    rejected: dict[str, int] = {reason: 0 for reason in REJECT_REASONS}
    kept: list[dict[str, Any]] = []
    for record in records:
        # 判定の順に除外理由を決め、最初に当たったものだけを数える
        reason = _reject_reason(record)
        if reason is not None:
            rejected[reason] += 1
            continue
        kept.append(_to_human_game(record))
    return kept, rejected


# {
#   "責務": {"_reject_reason": "1件の対局記録を除外すべき理由を返す。残すなら None を返す"},
#   "処理": ["source の有無を検査する", "両者の bot 判定を検査する", "指し手・結果・日付を検査する"],
#   "引数": {"record": "source 由来の対局記録（dict）"},
#   "戻り値": {"reason": "REJECT_REASONS の値。残す場合は None"},
#   "副作用": {},
#   "エラー": {},
#   "補足": ["bot 判定の値は True/False だけを有効とし、それ以外は確認不能として除外する"]
# }
def _reject_reason(record: dict[str, Any]) -> str | None:
    # 出典が無い記録は、どの source か追跡できないため除外する
    if not record.get("source"):
        return "missing_source"
    # 両者の bot 判定が明示的に False の時だけ人間同士と確認する
    flags = (record.get("is_bot_sente"), record.get("is_bot_gote"))
    if any(flag is None for flag in flags):
        return "bot_flag_unknown"
    if any(flag is not False for flag in flags):
        return "bot_or_ai_player"
    # 指し手が無い対局は教師にならない
    moves = record.get("moves")
    if not isinstance(moves, list) or not moves:
        return "no_moves"
    if record.get("result") not in RESULTS:
        return "invalid_result"
    if _parse_date(record.get("date")) is None:
        return "invalid_date"
    return None


# {
#   "責務": {"_to_human_game": "検査を通過した対局記録を、プレイヤー識別子を含まない HumanGame の形にする"},
#   "処理": ["source と game_id から SHA-256 のハッシュを作る", "棋力・棋力体系・指し手・結果・持ち時間を写す", "日付を年月に丸める"],
#   "引数": {"record": "_reject_reason を通過した対局記録（dict）"},
#   "戻り値": {"game": "HumanGame の形の dict"},
#   "副作用": {},
#   "エラー": {},
#   "補足": ["プレイヤー名・アカウント ID は複製しない", "棋力は source 固有の値のまま保持し、別 source の棋力と同一尺度として扱わない"]
# }
def _to_human_game(record: dict[str, Any]) -> dict[str, Any]:
    # 元の game_id を直接残さず、source との組のハッシュにする
    raw_id = f"{record['source']}:{record.get('game_id', '')}"
    game_id_hash = hashlib.sha256(raw_id.encode("utf-8")).hexdigest()
    parsed = _parse_date(record["date"])
    return {
        "source": record["source"],
        "game_id_hash": game_id_hash,
        "player_strength_sente": record.get("rating_sente"),
        "player_strength_gote": record.get("rating_gote"),
        "strength_system": record.get("strength_system"),
        "moves": list(record["moves"]),
        "result": record["result"],
        "time_control": record.get("time_control"),
        "date_bucket": f"{parsed.year:04d}-{parsed.month:02d}",
        "human_verified": True,
    }


# {
#   "責務": {"_parse_date": "YYYY-MM-DD 形式の日付文字列を date に変換する。不正なら None を返す"},
#   "処理": ["形式を正規表現で検査する", "存在する日付かを date で確かめる"],
#   "引数": {"text": "日付の文字列、または None"},
#   "戻り値": {"parsed": "date、または不正な時は None"},
#   "副作用": {},
#   "エラー": {},
#   "補足": ["存在しない日（2月30日など）は不正として扱う"]
# }
def _parse_date(text: Any) -> date | None:
    # 文字列以外は日付として扱わない
    if not isinstance(text, str):
        return None
    match = DATE_PATTERN.match(text)
    if match is None:
        return None
    try:
        return date(int(match.group(1)), int(match.group(2)), int(match.group(3)))
    except ValueError:
        return None
