"""手番の終了時に並列担当の枠数を検査する Stop フック。

台帳が無い環境では何もしない。枠が目安に届かず保留も無い時は、終了を 1 回だけ差し戻し、
同じ手番で候補を起動させる。差し戻し後もなお不足なら、無限に止めないよう終了を許す。
JSON 風コメント:
{
  "責務": { "main": "Stop 時に台帳の枠数を検査し、不足なら終了を差し戻す" },
  "引数": { "stdin": "Stop フックの JSON（stop_hook_active を見る）" },
  "戻り値": { "exit": "0=終了を許す、2=終了を差し戻す（stderr がモデルへ渡る）" },
  "副作用": { "stderr": "差し戻しの理由を書く" }
}
"""
import json
import subprocess
import sys
import os
from pathlib import Path


def main() -> int:
    # Stop フックの入力を読み、台帳があれば枠数を検査する
    try:
        payload = json.loads(sys.stdin.read() or "{}")
    except json.JSONDecodeError:
        payload = {}
    root = Path(os.environ.get("CLAUDE_PROJECT_DIR", ".")).resolve()
    ledger = root / ".claude" / "state" / "parallel_slots.json"
    if not ledger.exists():
        return 0
    guard = root / "tools" / "parallel_slot_guard.py"
    result = subprocess.run(
        [sys.executable, "-I", str(guard), "check"],
        cwd=str(root),
        capture_output=True,
        text=True,
        timeout=20,
    )
    if result.returncode == 0:
        return 0
    if payload.get("stop_hook_active"):
        # 既に 1 回差し戻し済み。無限に止めないため、終了は許す（不足は報告で明示する）
        print(result.stdout.strip(), file=sys.stderr)
        return 0
    print(
        result.stdout.strip()
        + "\n同じ手番で: 候補を選んで担当を起動し（run_in_background）、"
        "parallel_slot_guard.py start で登録する。候補が無い時だけ hold に理由を書く。",
        file=sys.stderr,
    )
    return 2


if __name__ == "__main__":
    sys.exit(main())
