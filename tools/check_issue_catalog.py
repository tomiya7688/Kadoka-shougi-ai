"""Issue カタログの網羅性と完了条件の記録を検査する。

責務: 開いている Issue 番号の一覧と doc/ai_catalog の記述を突き合わせ、
      漏れ・重複・未記入の完了条件を検出する。
      さらに、Issue の更新日時と各 Issue の確認日を比べ、確認後に更新された Issue を検出する。
処理: カタログの「### #番号」見出しを集め、各 Issue の完了条件（「- [x]」「- [ ]」行）に
      状態（実装場所あり / 未実装 / テストなし）が書かれているかを確認する。
      --issues-json があれば、各 Issue の「- 確認日: YYYY-MM-DD」行を読み、
      確認日の終わり（その日の 23:59:59.999999 UTC）より後に更新された Issue を「更新あり」とし、
      確認日の行が無い Issue を「確認日が無い」とする。
引数: --open-list 開いている Issue 番号を1行1件で書いたファイル（省略時はカタログ内の番号だけを検査）。
      --issues-json {"番号": "更新日時(ISO8601)"} の JSON ファイル（省略時は更新日時の検査をしない）。
戻り値: 問題が無ければ 0、あれば 1 と理由を標準出力へ出す。
副作用: なし（読み取りのみ）。
エラー: 番号を読めない行、読めないファイル、不正な JSON・日時があれば理由を出して 1 を返す。
補足: 番号の一覧は GitHub から `gh api` で取得して渡す。CI で使う場合は同じ形式のファイルを渡す。
      確認日は日付だけなので、同じ日の更新は「更新あり」にしない（日付が確認日より後のものだけ対象）。
"""

import argparse
import glob
import json
import os
import re
import sys
from datetime import date, datetime, time, timezone

CATALOG_DIR = os.path.join(os.path.dirname(__file__), "..", "doc", "ai_catalog")
HEADING = re.compile(r"^### #(\d+)\b")
CONDITION = re.compile(r"^\s*-\s*\[([ xX])\]\s*(.+)$")
STATUS_MARK = re.compile(r"（[^）]*(実装場所|未実装|テスト)[^）]*）")
CONFIRM_DATE = re.compile(r"^- 確認日: (\d{4}-\d{2}-\d{2})\s*$")


def collect_catalog(paths):
    """カタログの見出し番号と、各 Issue の完了条件行を集める。

    引数: paths（カタログの Markdown パス一覧）
    戻り値: {番号: [(完了条件の行, 状態が書かれているか)]}, 重複番号のリスト
    """
    found = {}
    dups = []
    for path in paths:
        current = None
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                m = HEADING.match(line)
                if m:
                    current = int(m.group(1))
                    if current in found:
                        dups.append(current)
                    found.setdefault(current, [])
                    continue
                c = CONDITION.match(line)
                if c and current is not None:
                    found[current].append((c.group(2), bool(STATUS_MARK.search(line))))
    return found, dups


def collect_confirm_dates(paths):
    """カタログの各 Issue 節から「- 確認日: YYYY-MM-DD」行を集める。

    引数: paths（カタログの Markdown パス一覧）
    戻り値: {番号: 確認日（date）または None（行が無い）}
    処理: 「### #番号」見出しの後、次の見出しまでの範囲で確認日行を探す。同じ節に複数あれば最初の行を使う。
    エラー: 確認日の形式が日付として不正な場合は ValueError を送出する（呼び出し側で捕まえる）。
    """
    result = {}
    for path in paths:
        current = None
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                m = HEADING.match(line)
                if m:
                    current = int(m.group(1))
                    result.setdefault(current, None)
                    continue
                c = CONFIRM_DATE.match(line)
                if c and current is not None and result.get(current) is None:
                    result[current] = date.fromisoformat(c.group(1))
    return result


def load_updates(path):
    """Issue の更新日時を JSON ファイルから読む。

    引数: path（{"番号": "更新日時(ISO8601)"} の JSON ファイル）
    戻り値: ({番号: 更新日時（UTC の datetime）}, エラーの理由または None)
    処理: 番号は整数の文字列であること、日時は ISO8601 であること（Z 付き・時刻なしの日付は UTC とみなす）を確認する。
    """
    try:
        with open(path, encoding="utf-8") as f:
            raw = json.load(f)
    except (OSError, UnicodeDecodeError) as e:
        return {}, f"読めないファイル: {path}（{e}）"
    except json.JSONDecodeError as e:
        return {}, f"不正な JSON: {path}（{e}）"
    if not isinstance(raw, dict):
        return {}, f"JSON は {{\"番号\": \"更新日時\"}} の辞書である必要があります: {path}"
    updates = {}
    for key, value in raw.items():
        if not str(key).isdigit():
            return {}, f"番号を読めないキー: {key!r}"
        try:
            dt = datetime.fromisoformat(str(value).replace("Z", "+00:00"))
        except ValueError:
            return {}, f"日時を読めない値: #{key} = {value!r}"
        if dt.tzinfo is None:
            dt = dt.replace(tzinfo=timezone.utc)
        updates[int(key)] = dt.astimezone(timezone.utc)
    return updates, None


def find_updated_after_confirm(updates, confirm_dates):
    """確認日より後に更新された Issue と、確認日の行が無い Issue を探す。

    引数: updates（{番号: 更新日時 UTC}）、confirm_dates（{番号: 確認日 date または None}）
    戻り値: (更新ありの問題文のリスト, 確認日が無い番号のリスト)
    処理: 確認日の終わり（その日の 23:59:59.999999 UTC）と更新日時を datetime で比べ、後なら「更新あり」とする。
    """
    messages = []
    for num in sorted(updates):
        confirm = confirm_dates.get(num)
        if confirm is None:
            continue
        confirm_end = datetime.combine(confirm, time(23, 59, 59, 999999), tzinfo=timezone.utc)
        if updates[num] > confirm_end:
            messages.append(
                f"更新あり: #{num}（確認日 {confirm.isoformat()}、更新 {updates[num].date().isoformat()}）"
            )
    no_date = sorted(num for num, d in confirm_dates.items() if d is None)
    return messages, no_date


def main():
    """コマンドライン引数を読み、カタログを検査して結果を出す。

    引数: なし（sys.argv を読む）
    戻り値: 終了コード（0: 問題なし、1: 問題あり）
    """
    ap = argparse.ArgumentParser()
    ap.add_argument("--open-list", help="開いている Issue 番号の一覧ファイル（1行1件）")
    ap.add_argument(
        "--issues-json",
        help='Issue の更新日時の JSON ファイル（{"番号": "更新日時(ISO8601)"}）。指定時は確認日と比べる',
    )
    args = ap.parse_args()

    paths = sorted(glob.glob(os.path.join(CATALOG_DIR, "ISSUES_*.md")))
    found, dups = collect_catalog(paths)
    problems = []

    if dups:
        problems.append(f"重複した Issue 番号: {sorted(set(dups))}")

    if args.open_list:
        wanted = set()
        # 読めないファイルは例外で落とさず、理由を出して 1 を返す
        try:
            with open(args.open_list, encoding="utf-8") as f:
                for line in f:
                    s = line.strip()
                    if not s:
                        continue
                    if not s.isdigit():
                        print(f"番号を読めない行: {s!r}")
                        return 1
                    wanted.add(int(s))
        except (OSError, UnicodeDecodeError) as e:
            print(f"読めないファイル: {args.open_list}（{e}）")
            return 1
        missing = sorted(wanted - set(found))
        extra = sorted(set(found) - wanted)
        if missing:
            problems.append(f"カタログに無い Issue（{len(missing)} 件）: {missing}")
        if extra:
            problems.append(f"開いていない Issue がカタログにある（{len(extra)} 件）: {extra}")

    if args.issues_json:
        updates, err = load_updates(args.issues_json)
        if err:
            print(err)
            return 1
        try:
            confirm_dates = collect_confirm_dates(paths)
        except ValueError as e:
            print(f"確認日を読めない行: {e}")
            return 1
        updated_msgs, no_date = find_updated_after_confirm(updates, confirm_dates)
        problems.extend(updated_msgs)
        problems.extend(f"確認日が無い: #{num}" for num in no_date)

    for num, conds in sorted(found.items()):
        if not conds:
            problems.append(f"#{num}: 完了条件が1件も書かれていません")
        for text, has_status in conds:
            if not has_status:
                problems.append(f"#{num}: 状態（実装場所 / 未実装 / テスト）が無い完了条件: {text[:60]}")

    if problems:
        for p in problems:
            print(p)
        print(f"問題 {len(problems)} 件")
        return 1
    print(f"問題なし（Issue {len(found)} 件）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
