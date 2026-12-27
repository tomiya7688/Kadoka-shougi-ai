"""並列担当の台帳を管理し、実行中の担当数が目安に届かない時は検査で不合格にする。

台帳は `<プロジェクト>/.claude/state/parallel_slots.json`（Git 管理外）。
場所は環境変数 CLAUDE_PROJECT_DIR を優先し、無ければこのファイルの親の親を使う。
主担当が担当の起動・完了のたびに `start` / `done` / `hold` で更新する。
`check` は Stop フックから呼ばれ、戻り値 2 は「枠が不足」だけに使う。
JSON 風コメント:
{
  "責務": { "main": "並列担当の台帳の更新（起動・完了・保留）と、枠数の検査を行う" },
  "引数": { "command": "start / done / hold / check / status のいずれか", "rest": "コマンドごとの引数" },
  "戻り値": { "exit": "0=満たされた・更新できた、1=使い方・台帳の異常（検査外）、2=枠が不足している（検査の差し戻し）" },
  "副作用": { "file": "台帳ファイルを読み書きする（一時ファイルを経て置き換える）" }
}
"""
import json
import os
import re
import sys
import time
from pathlib import Path

TARGET = 16
UPPER = 24
HOLD_SECONDS = 6 * 3600
ISSUE_PATTERN = re.compile(r"#\d+")
STALE_SECONDS = 12 * 3600
FORBIDDEN_HOLD_WORDS = ("仕様待ち", "判断待ち", "ユーザーの確認", "ユーザーの判断", "ユーザーに確認")
STATES = ("running", "done", "partial", "none")


def ledger_path() -> Path:
    # 台帳の絶対パスを決める。CLAUDE_PROJECT_DIR を優先し、無ければこのファイルの親の親を使う
    base = os.environ.get("CLAUDE_PROJECT_DIR") or str(Path(__file__).resolve().parent.parent)
    return Path(base).resolve() / ".claude" / "state" / "parallel_slots.json"


class LedgerError(Exception):
    # 台帳が壊れている時に投げる例外。検査では差し戻しの理由として表示する

    # {
    #   責務: [LedgerError: 台帳の異常を呼び出し元へ伝える例外]
    #   処理: [メッセージだけを保持する]
    # }
    pass


def load(path: Path) -> dict:
    # {
    #   責務: [load: 台帳を読み、形を確かめる]
    #   処理: [無ければ空の台帳、壊れていれば LedgerError]
    #   引数: [path: 台帳のパス]
    #   戻り値: [dict: agents（list）と hold（dict か空）を持つ台帳]
    #   エラー: [LedgerError: JSON が壊れている、または形が違う]
    # }
    if not path.exists():
        return {"agents": [], "hold": {}}
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise LedgerError(f"台帳が読めません（{path}）: {error}") from error
    if not isinstance(data, dict) or not isinstance(data.get("agents", []), list):
        raise LedgerError(f"台帳の形が違います（{path}）。agents は list にしてください。")
    data.setdefault("agents", [])
    if not isinstance(data.get("hold", {}), dict):
        data["hold"] = {}
    return data


def save(path: Path, data: dict) -> None:
    # {
    #   責務: [save: 台帳を一時ファイル経由で書き換える]
    #   処理: [一時ファイルへ書いてから os.replace で置き換え、途中で壊れないようにする]
    #   引数: [path: 台帳のパス] [data: 台帳の内容]
    #   副作用: [台帳ファイルを置き換える]
    # }
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(f"{path.name}.{os.getpid()}.tmp")
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, path)


def running(data: dict) -> list:
    # {
    #   責務: [running: 実行中の担当だけを返す]
    #   引数: [data: 台帳]
    #   戻り値: [list: state が running の担当]
    # }
    return [a for a in data.get("agents", []) if isinstance(a, dict) and a.get("state") == "running" and not is_stale(a)]


def is_stale(agent: dict, now: float = None) -> bool:
    # {
    #   責務: [is_stale: 12 時間を過ぎた実行中の行を古いものと判定する]
    #   処理: [started が無い行、または 12 時間以上前の行は古いとする]
    #   引数: [agent: 担当の行] [now: 現在時刻（UNIX 秒、省略時は現在）]
    #   戻り値: [bool: 古ければ True]
    # }
    now = time.time() if now is None else now
    started = agent.get("started")
    return not isinstance(started, (int, float)) or now - started > STALE_SECONDS


def active_hold(data: dict, now: float) -> str:
    # {
    #   責務: [active_hold: 有効期限内で Issue 番号つきの保留理由を返す]
    #   引数: [data: 台帳] [now: 現在時刻（UNIX 秒）]
    #   戻り値: [str: 有効な保留理由。無ければ空文字]
    # }
    hold = data.get("hold") or {}
    if not isinstance(hold, dict):
        return ""
    reason = str(hold.get("reason", "")).strip()
    until = hold.get("until", 0)
    if not reason or not isinstance(until, (int, float)) or until < now:
        return ""
    return reason


def cmd_start(path: Path, args: list) -> int:
    # {
    #   責務: [cmd_start: 担当を実行中として登録する]
    #   処理: [同じ担当 ID が実行中なら拒否し、無ければ追加する]
    #   引数: [path: 台帳のパス] [args: 担当ID, Issue番号, 作業場]
    #   戻り値: [int: 0=登録、1=使い方か重複の誤り]
    # }
    if len(args) < 3:
        print("使い方: start <担当ID> <Issue番号> <作業場>")
        return 1
    data = load(path)
    if any(a.get("id") == args[0] for a in running(data)):
        print(f"既に実行中の担当 ID です: {args[0]}")
        return 1
    data["agents"].append({"id": args[0], "issue": args[1], "worktree": args[2], "state": "running", "started": int(time.time())})
    save(path, data)
    print(f"登録: #{args[1]} 実行中 {len(running(data))} 件")
    return 0


def cmd_done(path: Path, args: list) -> int:
    # {
    #   責務: [cmd_done: 実行中の担当の結果を記録する]
    #   処理: [担当 ID の実行中の行を done / partial / none に変える]
    #   引数: [path: 台帳のパス] [args: 担当ID, 結果]
    #   戻り値: [int: 0=更新、1=使い方か該当なし]
    # }
    if len(args) < 2 or args[1] not in STATES[1:]:
        print("使い方: done <担当ID> done|partial|none")
        return 1
    data = load(path)
    hit = [a for a in running(data) if a.get("id") == args[0]]
    if not hit:
        print(f"実行中に該当なし: {args[0]}")
        return 1
    for a in hit:
        a["state"] = args[1]
    save(path, data)
    print(f"更新: {args[0]} -> {args[1]} 実行中 {len(running(data))} 件")
    return 0


def cmd_hold(path: Path, args: list) -> int:
    # {
    #   責務: [cmd_hold: 枠を埋められない理由を期限つきで記録する]
    #   処理: [理由に Issue 番号（#数字）が無ければ拒否する。6時間で失効する]
    #   引数: [path: 台帳のパス] [args: 理由（Issue 番号を含む）。空なら解除]
    #   戻り値: [int: 0=設定・解除、1=Issue 番号が無い]
    # }
    data = load(path)
    reason = " ".join(args).strip()
    if not reason:
        data["hold"] = {}
        save(path, data)
        print("保留を解除しました")
        return 0
    if not ISSUE_PATTERN.search(reason):
        print("保留の理由には Issue 番号（例: #123）を含めてください")
        return 1
    if any(word in reason for word in FORBIDDEN_HOLD_WORDS):
        print("「仕様待ち」「判断待ち」「ユーザー」を理由にした保留は禁じられています。主担当が最良案を選んで続けてください。")
        return 1
    data["hold"] = {"reason": reason, "until": int(time.time()) + HOLD_SECONDS}
    save(path, data)
    print("保留を設定しました（6 時間で失効）")
    return 0


def cmd_check(path: Path, _args: list) -> int:
    # {
    #   責務: [cmd_check: 実行中の担当数を検査する]
    #   処理: [目安以上なら 0、上限超過は警告つきで 0、不足で保留も無ければ 2、台帳の異常は 2 と理由]
    #   引数: [path: 台帳のパス]
    #   戻り値: [int: 0=満たされた、2=不足または台帳の異常]
    # }
    try:
        data = load(path)
    except LedgerError as error:
        print(f"台帳の異常: {error} 直して、もう一度 check してください。")
        return 2
    n = len(running(data))
    stale = [a for a in data.get("agents", []) if isinstance(a, dict) and a.get("state") == "running" and is_stale(a)]
    if stale:
        print(f"警告: 12 時間を過ぎた実行中の行が {len(stale)} 件あります（数えていません）。done か start し直しで整理してください。")
    hold = active_hold(data, time.time())
    if n > UPPER:
        print(f"警告: 実行中 {n} 件は上限 {UPPER} 件を超えています。")
    if n >= TARGET:
        print(f"OK 実行中 {n} 件（目安 {TARGET}）")
        return 0
    if hold:
        print(f"保留あり（実行中 {n} 件）: {hold}")
        return 0
    print(f"不足: 実行中 {n} 件、目安 {TARGET} 件。候補を同じ手番で起動するか、hold に Issue 番号つきの理由を書く。")
    return 2


def cmd_status(path: Path, _args: list) -> int:
    # {
    #   責務: [cmd_status: 実行中の担当を一覧表示する]
    #   引数: [path: 台帳のパス]
    #   戻り値: [int: 0=表示できた、2=台帳の異常]
    # }
    try:
        data = load(path)
    except LedgerError as error:
        print(f"台帳の異常: {error}")
        return 2
    for a in running(data):
        print(f"{a.get('id')}\t#{a.get('issue')}\t{a.get('worktree')}")
    print(f"実行中 {len(running(data))} 件 / 目安 {TARGET}")
    return 0


COMMANDS = {"start": cmd_start, "done": cmd_done, "hold": cmd_hold, "check": cmd_check, "status": cmd_status}


def main(argv: list) -> int:
    # {
    #   責務: [main: 引数からコマンドを選んで実行する]
    #   引数: [argv: コマンドライン引数]
    #   戻り値: [int: 各コマンドの終了コード、使い方の誤りは 1]
    # }
    if len(argv) < 2 or argv[1] not in COMMANDS:
        print("使い方: parallel_slot_guard.py start|done|hold|check|status ...")
        return 1
    return COMMANDS[argv[1]](ledger_path(), argv[2:])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
