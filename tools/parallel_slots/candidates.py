"""並列担当の候補を出す検査。open な非 PR Issue のうち、実行中でないものを列挙する。

除外するのは台帳で state が running（実行中）の Issue だけである。done・partial・none などは除外しない。
open PR・リモート枝・commit の有無・main の実装の有無は除外理由にしない。
台帳は `.claude/state/parallel_slots.json`（Git 管理外）で、形は CLAUDE.md の「Issue の完了判定」節に従う（トップレベルに agents の list と hold の辞書）。
台帳が無ければ除外は無い（最初の start で台帳ができる）。台帳が壊れていれば候補を出さず終了コード 1 にする。
使い方: python3 -I tools/parallel_slots/candidates.py <台帳 parallel_slots.json> <open Issue の tsv>
Issue の tsv は1行ごとに「番号<TAB>タイトル」で、番号は `#` 付きでも無くてもよい。
"""
import json
import sys
from pathlib import Path

# 候補から除外する台帳の state（実行中の担当の Issue だけ）
EXCLUDED_STATES = ("running",)


class LedgerError(Exception):
    # 台帳が読めない・形が違う時に投げる例外。候補を出さず、理由を表示する

    # {
    #   "責務": { "LedgerError": "台帳の異常を呼び出し元へ伝える" },
    #   "処理": ["メッセージだけを保持する"],
    #   "補足": ["二重起動を防ぐため、壊れた台帳では候補を出さない"]
    # }
    pass


# {
#   "責務": { "normalize_issue": "Issue 番号を比較用の文字列にそろえる" },
#   "処理": ["前後の空白を除く", "先頭の # を外す"],
#   "引数": { "value": "台帳の issue 欄、または Issue 一覧の番号欄（文字列・数値）" },
#   "戻り値": { "number": "比較に使う番号の文字列（例: 123）" },
#   "補足": ["台帳は番号を文字列で書くが、数値で書かれていても同じ番号として扱う"]
# }
def normalize_issue(value):
    # 前後の空白と先頭の # を外して文字列にする
    return str(value).strip().lstrip("#").strip()


# {
#   "責務": { "running_issues": "台帳で実行中の Issue 番号を集める" },
#   "処理": ["台帳 JSON を読む（無ければ空の台帳として扱う）", "agents の各行のうち state が running のものを選ぶ", "その issue 欄を正規化して集合に入れる"],
#   "引数": { "ledger_path": "台帳 parallel_slots.json のパス" },
#   "戻り値": { "running": "除外対象の Issue 番号の集合（文字列）" },
#   "エラー": { "LedgerError": "JSON が壊れている、または agents が list でない" },
#   "補足": ["台帳の列定義: 各 agents 行は id（担当 ID の文字列）・issue（Issue 番号の整数を文字列で書く、`#` なし）・worktree（作業場のパス）・state（running / done / partial / none）・started（開始の UNIX 秒）", "running は古さに関係なく除外する（二重起動を防ぐため）", "done・partial・none・failed など running 以外は除外しない（再投入の候補に残す）"]
# }
def running_issues(ledger_path):
    # 集合を空で作る
    running = set()
    path = Path(ledger_path)
    # 台帳が無い時は、まだ担当を登録していないので除外は無い
    if not path.exists():
        return running
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise LedgerError(f"台帳が読めません（{path}）: {error}") from error
    if not isinstance(data, dict) or not isinstance(data.get("agents", []), list):
        raise LedgerError(f"台帳の形が違います（{path}）。agents は list にしてください。")
    for agent in data.get("agents", []):
        # 行が辞書で、state が除外対象で、issue がある行だけを集める
        if isinstance(agent, dict) and agent.get("state") in EXCLUDED_STATES and agent.get("issue") not in (None, ""):
            running.add(normalize_issue(agent["issue"]))
    return running


# {
#   "責務": { "candidates": "open な非 PR Issue のうち、実行中でない候補を列挙する" },
#   "処理": ["台帳から除外する Issue 番号を集める", "Issue 一覧の tsv を行ごとに読む", "除外されていない行を (番号, タイトル) として集める"],
#   "引数": { "ledger_path": "台帳 parallel_slots.json のパス", "issues_path": "番号とタイトルをタブ区切りで並べた open Issue の tsv のパス" },
#   "戻り値": { "result": "(番号, タイトル) の列" },
#   "エラー": { "LedgerError": "台帳が壊れている時（running_issues から伝える）" },
#   "補足": ["open PR・リモート枝・commit の有無・main の実装の有無は除外理由にしない"]
# }
def candidates(ledger_path, issues_path):
    # 除外する Issue 番号の集合
    running = running_issues(ledger_path)
    result = []
    with open(issues_path, encoding="utf-8") as f:
        for line in f:
            cols = line.rstrip("\n").split("\t", 1)
            # 番号とタイトルの2列があり、実行中でない行だけを候補にする
            if len(cols) == 2 and normalize_issue(cols[0]) not in running:
                result.append((normalize_issue(cols[0]), cols[1]))
    return result


# {
#   "責務": { "main": "引数の台帳と Issue 一覧から候補を表示する" },
#   "処理": ["引数が3個（プログラム名を含む）か確認する", "台帳の異常は理由を表示して 1 を返す", "候補を1行ずつ番号とタイトルのタブ区切りで表示する"],
#   "引数": { "argv": "sys.argv 形式の引数列（[0] はプログラム名、[1] は台帳、[2] は Issue 一覧の tsv）" },
#   "戻り値": { "code": "成功時は 0、台帳の異常は 1、引数不足時は 2" },
#   "エラー": { "引数不足": "使い方（モジュールの説明）を表示して終了コード 2 を返す", "台帳の異常": "理由を表示して終了コード 1 を返す" }
# }
def main(argv):
    # 引数が足りない時は使い方を出す
    if len(argv) != 3:
        print(__doc__)
        return 2
    try:
        rows = candidates(argv[1], argv[2])
    except LedgerError as error:
        print(f"台帳の異常: {error}")
        return 1
    for number, title in rows:
        print(f"{number}\t{title}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
