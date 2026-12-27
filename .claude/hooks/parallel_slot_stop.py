"""手番の終了時に並列担当の枠数を検査する Stop フック。

枠が不足（検査の終了コード 2）の時だけ、終了を 1 回差し戻す。同じ手番で 2 回目以降は終了を許す。
検査そのものの失敗（起動できない・時間切れ）は差し戻さず、理由を表示して終了を許す。
JSON 風コメント:
{
  "責務": { "main": "Stop 時に枠数を検査し、不足の時だけ終了を 1 回差し戻す" },
  "引数": { "stdin": "Stop フックの JSON（stop_hook_active を見る）" },
  "戻り値": { "exit": "0=終了を許す、2=終了を差し戻す（stderr がモデルへ渡る）" },
  "副作用": { "stderr": "差し戻し・警告の理由を書く" }
}
"""
import json
import os
import subprocess
import sys
from pathlib import Path


def project_root() -> Path:
    # {
    #   責務: [project_root: プロジェクトの根を決める]
    #   処理: [CLAUDE_PROJECT_DIR を優先し、無ければこのファイルの親の親]
    #   戻り値: [Path: プロジェクトの根]
    # }
    return Path(os.environ.get("CLAUDE_PROJECT_DIR") or Path(__file__).resolve().parent.parent.parent).resolve()


def read_payload() -> dict:
    # {
    #   責務: [read_payload: Stop フックの入力 JSON を読む]
    #   処理: [辞書でなければ空の辞書を返す]
    #   戻り値: [dict: 入力の辞書]
    # }
    try:
        payload = json.loads(sys.stdin.read() or "{}")
    except json.JSONDecodeError:
        return {}
    return payload if isinstance(payload, dict) else {}


def run_check(root: Path) -> subprocess.CompletedProcess:
    # {
    #   責務: [run_check: 枠数の検査コマンドを実行する]
    #   引数: [root: プロジェクトの根]
    #   戻り値: [CompletedProcess: 検査の終了コードと出力]
    #   エラー: [subprocess.TimeoutExpired・OSError: 呼び出し元で扱う]
    # }
    return subprocess.run(
        [sys.executable, "-I", str(root / "tools" / "parallel_slot_guard.py"), "check"],
        cwd=str(root),
        capture_output=True,
        text=True,
        timeout=20,
        env={**os.environ, "CLAUDE_PROJECT_DIR": str(root)},
    )


def main() -> int:
    # {
    #   責務: [main: 検査を実行し、不足の時だけ差し戻す]
    #   処理: [台帳が無い手番は検査しない（担当を 1 件も登録していない）。検査 2 の時だけ 1 回差し戻す]
    #   戻り値: [int: 0=終了を許す、2=差し戻す]
    # }
    payload = read_payload()
    root = project_root()
    if not (root / ".claude" / "state" / "parallel_slots.json").exists():
        # 台帳が無い手番は、並列担当をまだ登録していない（質問への回答など）とみなして検査しない
        return 0
    try:
        result = run_check(root)
    except (subprocess.TimeoutExpired, OSError) as error:
        print(f"枠の検査を実行できませんでした（差し戻さずに終了を許します）: {error}", file=sys.stderr)
        return 0
    if result.returncode == 0:
        if result.stdout.strip():
            print(result.stdout.strip(), file=sys.stderr)
        return 0
    if result.returncode != 2:
        print(f"枠の検査が異常終了しました（終了コード {result.returncode}）: {result.stdout.strip()}", file=sys.stderr)
        return 0
    if payload.get("stop_hook_active"):
        # 既に 1 回差し戻し済み。無限に止めないため、終了は許す（不足は出力で明示する）
        print(result.stdout.strip(), file=sys.stderr)
        return 0
    print(
        result.stdout.strip()
        + "\n同じ手番で: 候補を選んで担当を起動し（run_in_background）、"
        "parallel_slot_guard.py start で登録する。候補が無い時だけ、残りの作業（remaining_work.py）が 0 件と示せた場合に限り、hold に Issue 番号つきの理由を書く。",
        file=sys.stderr,
    )
    return 2


if __name__ == "__main__":
    sys.exit(main())
