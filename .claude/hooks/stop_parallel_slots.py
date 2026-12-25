"""手番を終える前に、並列担当の台帳を検査する Stop フック。

台帳の実行中が 16 件未満で、候補が尽きたと記録されていなければ終了コード 2 で止める。
台帳の場所は環境変数 KADOKA_SLOT_LEDGER。既定は scratchpad の台帳。
候補が尽きた場合は、台帳と同じフォルダの exhausted に理由を 1 行書く。
"""
import os
import subprocess
import sys

# 既定の台帳の場所（セッションの scratchpad）。環境変数で上書きできる。
DEFAULT_LEDGER = "/tmp/claude-0/s/312296293341/scratchpad/slots/ledger.tsv"
TARGET = 16


def main() -> int:
    """台帳を読み、不足があれば理由を出して終了コード 2 を返す。

    引数: なし（台帳の場所は環境変数）。
    戻り値: 0 は通過、2 は手番終了を止める。
    副作用: 不足時は標準エラーに案内を出す。
    エラー: 台帳が無い場合は止める（検査できないため）。
    補足: 完了担当の台帳更新を強制するための最後の確認。
    """
    ledger = os.environ.get("KADOKA_SLOT_LEDGER", DEFAULT_LEDGER)
    folder = os.path.dirname(ledger)
    if not os.path.exists(ledger):
        print(f"台帳が無い: {ledger}。並列担当を台帳に登録してから終えること。", file=sys.stderr)
        return 2
    running = 0
    with open(ledger, encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) >= 3 and parts[2] == "running":
                running += 1
    if running < TARGET and not os.path.exists(os.path.join(folder, "exhausted")):
        print(f"実行中の担当が {running} 件（目安 {TARGET}）。同じ手番で補充するか、候補が尽きたら {folder}/exhausted に理由を書いてから終えること。", file=sys.stderr)
        return 2
    pr = subprocess.run([sys.executable, os.path.join(os.path.dirname(__file__), "..", "parallel_slots", "pr_check.py")], env=dict(os.environ, KADOKA_SLOT_LEDGER=ledger))
    return pr.returncode
    if os.path.exists(os.path.join(folder, "exhausted")):
        return 0
    print(
        f"実行中の担当が {running} 件（目安 {TARGET}）。同じ手番で補充するか、"
        f"候補が尽きたら {folder}/exhausted に理由を書いてから終えること。",
        file=sys.stderr,
    )
    return 2


if __name__ == "__main__":
    sys.exit(main())
