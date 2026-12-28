#!/usr/bin/env python3
"""全公式AIの接続計画（#498）の表が、名簿・Registry の規則・学習プロファイルの検査に合うか確かめる。"""

from __future__ import annotations

import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "league_learning"))

import learning_profile  # noqa: E402

DOC = REPO / "doc" / "development"
# 子ページと期待する行数。
PAGES = {"AI_CONNECTION_PLAN_NAMED.md": 103, "AI_CONNECTION_PLAN_PURE.md": 59}
COLUMNS = ("order", "name", "issue", "family", "profile", "history", "learner", "metric", "fixture", "module", "depends", "verdict")
PROFILES = {"SEARCH", "NN", "LEARN", "RANDOM", "RULE", "EXTERNAL"}
# ParticipantRegistry の token 規則（英数字で始まり、英数字と . _ - だけ）。
TOKEN = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*\Z")
UNSUPPORTED_METRIC = "未対応"


# {
#   "責務": {"parse_rows": "Markdown の欠落表の行を、列名つきの辞書の一覧にする"},
#   "処理": ["順の列が数字の行だけを取り出す", "列数が違う行は ValueError にする"],
#   "引数": {"text": "子ページの本文"},
#   "戻り値": {"rows": "行の辞書の一覧"},
#   "エラー": {"ValueError": "列数が合わないとき"}
# }
def parse_rows(text: str) -> list[dict[str, str]]:
    rows = []
    for line in text.splitlines():
        if not re.match(r"\|\s*\d+\s*\|", line):
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if len(cells) != len(COLUMNS):
            raise ValueError(f"列数が違います: {line}")
        rows.append(dict(zip(COLUMNS, cells)))
    return rows


# {
#   "責務": {"build_profile": "学習器がある行から、共通値を補った学習プロファイルを組み立てる"},
#   "処理": ["行の family・fixture・学習器・指標と、親ページの共通値を辞書にする"],
#   "引数": {"row": "欠落表の1行"},
#   "戻り値": {"profile": "learning_profile.validate_profile に渡す辞書"},
#   "補足": ["min_gain と min_games は親ページと同じ暫定値（#498）"]
# }
def build_profile(row: dict[str, str]) -> dict:
    return {
        "ai_id": row["family"].strip("`"),
        "purpose": row["fixture"],
        "target_metric": row["metric"],
        "comparison": {"opponents": ["previous"], "conditions": "先後交代・同じ時間予算"},
        "adoption": {"metric": row["metric"], "min_gain": 0, "min_games": 200},  # 暫定値 #498
        "data": {"source": "recorded", "holdout": "game-split"},
        "learner": {"kind": row["learner"]},
    }


# {
#   "責務": {"check_rows": "全行の件数・重複・token・区分・学習プロファイルを検査する"},
#   "処理": ["順と名前と family の重複を調べる", "token と型と履歴と必須欄を調べる", "学習器がある行のプロファイルを検査する"],
#   "引数": {"rows": "全ページの行", "roster": "名簿の本文（名前の照合に使う）"},
#   "戻り値": {"errors": "不備の一覧（空なら合格）"}
# }
def check_rows(rows: list[dict[str, str]], roster: str) -> list[str]:
    errors = []
    if sorted(int(row["order"]) for row in rows) != list(range(1, sum(PAGES.values()) + 1)):
        errors.append("順が 1〜162 の一意な並びではありません")
    for key in ("name", "family"):
        values = [row[key] for row in rows]
        errors += [f"{key} が重複しています: {v}" for v in sorted({v for v in values if values.count(v) > 1})]
    for row in rows:
        name = row["name"]
        if not TOKEN.match(row["family"].strip("`")):
            errors.append(f"{name}: family が token ではありません")
        if row["profile"] not in PROFILES:
            errors.append(f"{name}: 型が不明です")
        if row["history"] not in ("必須", "任意"):
            errors.append(f"{name}: 履歴の値が不明です")
        errors += [f"{name}: {key} が空です" for key in COLUMNS if not row[key]]
        if name not in roster:
            errors.append(f"{name}: 名簿にありません")
        if row["learner"] == "なし":
            if row["metric"] != "-":
                errors.append(f"{name}: 学習しない行に指標があります")
        elif row["metric"] != UNSUPPORTED_METRIC:
            errors += [f"{name}: {reason}" for reason in learning_profile.validate_profile(build_profile(row))]
    return errors


# {
#   "責務": {"main": "子ページを読んで検査し、合否を終了コードで返す"},
#   "処理": ["各ページの行数を確かめる", "check_rows の不備を表示する"],
#   "戻り値": {"code": "合格は 0、不備は 1"}
# }
def main() -> int:
    errors = []
    rows = []
    for page, expected in PAGES.items():
        page_rows = parse_rows((DOC / page).read_text(encoding="utf-8"))
        if len(page_rows) != expected:
            errors.append(f"{page}: 行数が {len(page_rows)} です（期待 {expected}）")
        rows += page_rows
    roster = (DOC / "FIRST_LEAGUE_ROSTER.md").read_text(encoding="utf-8")
    roster += (DOC / "AI_BUILD_QUEUE.md").read_text(encoding="utf-8")
    errors += check_rows(rows, roster)
    for error in errors:
        print(f"不備: {error}", file=sys.stderr)
    if not errors:
        print(f"OK: {len(rows)} 行")
    return 1 if errors else 0


if __name__ == "__main__":
    raise SystemExit(main())
