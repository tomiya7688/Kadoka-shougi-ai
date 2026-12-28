#!/usr/bin/env python3
"""対局結果ストア（JSON Lines）から、League GUI 用の表示データ（JSON）を作る。

使い方: python3 tools/league_dashboard/league_view.py --matches <matches.jsonl> [--out <view.json>]

対局の実行・Rating の更新は行わない。結果ストアの1行1対局を読み、参加者の組ごと・持ち時間ごとに
勝ち・負け・引き分け・先手数を集計する。画面側（ui/league_dashboard）は、この集計を選んだ参加者で足し合わせる。
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

# 表示データの識別子と版。画面側はこの版を確かめてから読む。
VIEW_SCHEMA = "kadoka.league_dashboard"
VIEW_SCHEMA_VERSION = 1
# 対局結果ストア v1 の結果の値。
RESULTS = ("win_sente", "win_gote", "draw", "incomplete")
# 対局結果ストア v1 の必須項目。
REQUIRED_KEYS = ("match_id", "sente", "gote", "time_config", "result", "record_reference")
# 持ち時間の必須項目。秒読みか一手時間のどちらか一方を持つ。
TIME_MAIN_KEY = "main_ms"
TIME_EXTRA_KEYS = ("byoyomi_ms", "per_move_ms")
# GameRecord の game_id（26 文字の大文字 Crockford base32）。
ULID_PATTERN = re.compile(r"^[0-9A-HJKMNP-TV-Z]{26}$")


# {
#   "責務": {"LeagueViewError": "結果ストアの読み込みや検査の失敗を、行番号付きの失敗として表す"},
#   "処理": ["メッセージを保持する"],
#   "エラー": {"LeagueViewError": "形式違い・重複 match_id・読み込み失敗のとき送出される"}
# }
class LeagueViewError(Exception):
    pass


# {
#   "責務": {"validate_match_record": "1対局のレコードが対局結果ストア v1 の規則を満たすか検査する"},
#   "処理": ["必須項目の有無を見る", "参加者 ID が空でなく、先手と後手が異なるか見る", "結果が既知の値か見る", "持ち時間が非負の整数で、秒読みか一手時間を1つ持つか見る", "record_reference が ULID 形式か見る"],
#   "引数": {"record": "JSON から読んだ1対局のオブジェクト"},
#   "戻り値": {"record": "検査を通した同じオブジェクト"},
#   "副作用": [],
#   "エラー": {"LeagueViewError": "規則違反のとき、違反の内容を日本語で送出する"},
#   "補足": ["bool は整数として数えない（JSON の true を 1 と扱わない）"]
# }
def validate_match_record(record):
    if not isinstance(record, dict):
        raise LeagueViewError("対局レコードはオブジェクトではありません。")
    for key in REQUIRED_KEYS:
        if key not in record:
            raise LeagueViewError(f"必須項目がありません: {key}")
    for key in ("match_id", "sente", "gote"):
        if not isinstance(record[key], str) or record[key] == "":
            raise LeagueViewError(f"{key} は空でない文字列にしてください。")
    if record["sente"] == record["gote"]:
        raise LeagueViewError("先手と後手が同じ参加者です。")
    if record["result"] not in RESULTS:
        raise LeagueViewError(f"未知の結果です: {record['result']}")
    time_config = record["time_config"]
    if not isinstance(time_config, dict):
        raise LeagueViewError("time_config はオブジェクトにしてください。")
    main_ms = time_config.get(TIME_MAIN_KEY)
    if not _is_non_negative_int(main_ms):
        raise LeagueViewError("main_ms は 0 以上の整数にしてください。")
    extras = [k for k in TIME_EXTRA_KEYS if k in time_config]
    if len(extras) != 1:
        raise LeagueViewError("秒読み(byoyomi_ms)か一手時間(per_move_ms)のどちらか1つを指定してください。")
    if not _is_non_negative_int(time_config[extras[0]]):
        raise LeagueViewError(f"{extras[0]} は 0 以上の整数にしてください。")
    if not isinstance(record["record_reference"], str) or not ULID_PATTERN.match(record["record_reference"]):
        raise LeagueViewError("record_reference は 26 文字の大文字 ULID にしてください。")
    return record


# {
#   "責務": {"_is_non_negative_int": "値が 0 以上の整数（bool を除く）か判定する"},
#   "引数": {"value": "判定する値"},
#   "戻り値": {"ok": "条件を満たすなら True"},
#   "副作用": [],
#   "エラー": {}
# }
def _is_non_negative_int(value):
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


# {
#   "責務": {"load_match_records": "対局結果ストア（JSON Lines）を読み、検査済みの対局レコードの一覧を返す"},
#   "処理": ["UTF-8 で読む", "空行を拒否する", "1行を JSON として読み、検査する", "同じ match_id が2回あれば拒否する"],
#   "引数": {"path": "対局結果ストアのファイル"},
#   "戻り値": {"records": "検査済みのレコードの一覧（ファイルの順）"},
#   "副作用": ["ファイルを読む"],
#   "エラー": {"LeagueViewError": "読み込み失敗・JSON 不正・規則違反・match_id の重複で送出する"}
# }
def load_match_records(path):
    try:
        text = Path(path).read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as exc:
        raise LeagueViewError(f"対局結果を読めません: {exc}") from exc
    records = []
    seen_ids = set()
    for line_no, line in enumerate(text.splitlines(), start=1):
        if line.strip() == "":
            raise LeagueViewError(f"{line_no} 行目: 空行は使えません。")
        try:
            record = json.loads(line)
        except json.JSONDecodeError as exc:
            raise LeagueViewError(f"{line_no} 行目: JSON として読めません: {exc}") from exc
        try:
            validate_match_record(record)
        except LeagueViewError as exc:
            raise LeagueViewError(f"{line_no} 行目: {exc}") from exc
        if record["match_id"] in seen_ids:
            raise LeagueViewError(f"{line_no} 行目: match_id が重複しています: {record['match_id']}")
        seen_ids.add(record["match_id"])
        records.append(record)
    return records


# {
#   "責務": {"time_key": "持ち時間の設定を、比較に使う1つの文字列にする"},
#   "処理": ["main_ms と、秒読みか一手時間のどちらかを取り出す", "キー名の昇順で key=value を , で連結する"],
#   "引数": {"time_config": "検査済みの持ち時間の設定"},
#   "戻り値": {"key": "例: main_ms=60000,byoyomi_ms=5000"},
#   "副作用": [],
#   "エラー": {}
# }
def time_key(time_config):
    parts = [TIME_MAIN_KEY] + [k for k in TIME_EXTRA_KEYS if k in time_config]
    return ",".join(f"{k}={time_config[k]}" for k in sorted(parts))


# {
#   "責務": {"build_view": "検査済みの対局レコードから、参加者の組・持ち時間ごとの集計を作る"},
#   "処理": ["incomplete は件数だけ数えて集計から外す", "参加者 ID を昇順に並べた組（a < b）に揃える", "組・持ち時間ごとに勝ち・負け・引き分け・先手数を足す"],
#   "引数": {"records": "検査済みの対局レコードの一覧"},
#   "戻り値": {"view": "schema, game_count, incomplete_count, participants, time_controls, pairs を持つ辞書"},
#   "副作用": [],
#   "エラー": {},
#   "補足": ["pairs の a_wins は a の勝ち、b_wins は b の勝ち、a_sente_games は a が先手だった局数"]
# }
def build_view(records):
    pairs = {}
    incomplete_count = 0
    participants = set()
    time_keys = set()
    for record in records:
        if record["result"] == "incomplete":
            incomplete_count += 1
            continue
        a, b = sorted((record["sente"], record["gote"]))
        key = (a, b, time_key(record["time_config"]))
        pair = pairs.setdefault(key, {"a": a, "b": b, "time": key[2], "games": 0, "a_wins": 0, "b_wins": 0, "draws": 0, "a_sente_games": 0})
        pair["games"] += 1
        if record["sente"] == a:
            pair["a_sente_games"] += 1
        if record["result"] == "draw":
            pair["draws"] += 1
        else:
            winner = record["sente"] if record["result"] == "win_sente" else record["gote"]
            pair["a_wins" if winner == a else "b_wins"] += 1
        participants.update((a, b))
        time_keys.add(key[2])
    ordered_pairs = [pairs[k] for k in sorted(pairs)]
    return {
        "schema": VIEW_SCHEMA,
        "schema_version": VIEW_SCHEMA_VERSION,
        "game_count": sum(p["games"] for p in ordered_pairs),
        "incomplete_count": incomplete_count,
        "participants": sorted(participants),
        "time_controls": sorted(time_keys),
        "pairs": ordered_pairs,
    }


# {
#   "責務": {"main": "CLI の入口。結果ストアを読み、表示データの JSON を出力する"},
#   "処理": ["引数を読む", "対局結果を読み検査する", "集計を作る", "--out があればファイルへ、無ければ標準出力へ書く"],
#   "引数": {"argv": "コマンドライン引数（省略時は sys.argv）"},
#   "戻り値": {"status": "正常なら 0、失敗なら 1"},
#   "副作用": ["--out のファイルを書く、または標準出力へ書く"],
#   "エラー": {"LeagueViewError": "標準エラーに理由を出して 1 を返す"}
# }
def main(argv=None):
    parser = argparse.ArgumentParser(description="対局結果ストアから League 画面の表示データを作る")
    parser.add_argument("--matches", required=True, help="対局結果ストア（JSON Lines）のパス")
    parser.add_argument("--out", help="出力する JSON のパス（省略時は標準出力）")
    args = parser.parse_args(argv)
    try:
        view = build_view(load_match_records(args.matches))
    except LeagueViewError as exc:
        print(f"エラー: {exc}", file=sys.stderr)
        return 1
    text = json.dumps(view, ensure_ascii=False, sort_keys=True, indent=2) + "\n"
    if args.out:
        Path(args.out).write_text(text, encoding="utf-8")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
