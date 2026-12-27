"""並列担当の台帳を管理し、実行中の担当数が目安に届かない時は検査で不合格にする。

台帳は `.claude/state/parallel_slots.json`（Git には入れない）。主担当が担当の起動・完了の
たびに `start` / `done` / `hold` で更新する。検査（`check`）は Stop フックから呼ばれ、
実行中が目安に届かず、保留理由も無い時に終了コード 2 を返す。
JSON 風コメント:
{
  "責務": { "main": "並列担当の台帳の更新（起動・完了・保留）と、枠数の検査を行う" },
  "引数": { "command": "start / done / hold / check / status のいずれか", "rest": "コマンドごとの引数" },
  "戻り値": { "exit": "0=満たされている・更新できた、1=使い方の誤り、2=枠が不足している" },
  "副作用": { "file": "台帳ファイルを読み書きする" }
}
"""
import json
import sys
from pathlib import Path

TARGET = 16
LEDGER = Path(".claude/state/parallel_slots.json")


def load(path: Path) -> dict:
    # 台帳を読む。無ければ空の台帳を返す
    if not path.exists():
        return {"agents": [], "hold": ""}
    return json.loads(path.read_text(encoding="utf-8"))


def save(path: Path, data: dict) -> None:
    # 台帳を書き出す。親ディレクトリが無ければ作る
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def running(data: dict) -> list:
    # 実行中の担当だけを返す
    return [a for a in data.get("agents", []) if a.get("state") == "running"]


def cmd_start(path: Path, args: list) -> int:
    # 担当を実行中として登録する。引数: <担当ID> <Issue番号> <作業場>
    if len(args) < 3:
        print("使い方: start <担当ID> <Issue番号> <作業場>")
        return 1
    data = load(path)
    data.setdefault("agents", []).append({"id": args[0], "issue": args[1], "worktree": args[2], "state": "running"})
    save(path, data)
    print(f"登録: #{args[1]} 実行中 {len(running(data))} 件")
    return 0


def cmd_done(path: Path, args: list) -> int:
    # 担当の状態を終了（done / partial / none）にする。引数: <担当ID> <結果>
    if len(args) < 2 or args[1] not in ("done", "partial", "none"):
        print("使い方: done <担当ID> done|partial|none")
        return 1
    data = load(path)
    hit = [a for a in data.get("agents", []) if a.get("id") == args[0] and a.get("state") == "running"]
    if not hit:
        print(f"実行中に該当なし: {args[0]}")
        return 1
    for a in hit:
        a["state"] = args[1]
    save(path, data)
    print(f"更新: {args[0]} -> {args[1]} 実行中 {len(running(data))} 件")
    return 0


def cmd_hold(path: Path, args: list) -> int:
    # 枠を埋められない理由を書く。空文字で解除する。引数: <理由（Issue番号つき）>
    data = load(path)
    data["hold"] = " ".join(args).strip()
    save(path, data)
    print("保留を設定しました" if data["hold"] else "保留を解除しました")
    return 0


def cmd_check(path: Path, _args: list) -> int:
    # 枠数を検査する。目安に届けば 0、届かず保留も無ければ 2
    data = load(path)
    n = len(running(data))
    hold = (data.get("hold") or "").strip()
    if n >= TARGET:
        print(f"OK 実行中 {n} 件（目安 {TARGET}）")
        return 0
    if hold:
        print(f"保留あり（実行中 {n} 件）: {hold}")
        return 0
    print(f"不足: 実行中 {n} 件、目安 {TARGET} 件。候補を同じ手番で起動するか、hold に理由（Issue番号つき）を書く。")
    return 2


def cmd_status(path: Path, _args: list) -> int:
    # 実行中の一覧を表示する
    data = load(path)
    for a in running(data):
        print(f"{a.get('id')}\t#{a.get('issue')}\t{a.get('worktree')}")
    print(f"実行中 {len(running(data))} 件 / 目安 {TARGET}")
    return 0


COMMANDS = {"start": cmd_start, "done": cmd_done, "hold": cmd_hold, "check": cmd_check, "status": cmd_status}


def main(argv: list) -> int:
    # 引数を解釈して該当コマンドを実行する
    if len(argv) < 2 or argv[1] not in COMMANDS:
        print("使い方: parallel_slot_guard.py start|done|hold|check|status ...")
        return 1
    return COMMANDS[argv[1]](LEDGER, argv[2:])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
