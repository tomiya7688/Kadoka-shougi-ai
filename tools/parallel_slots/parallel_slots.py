"""並列担当の台帳を読み、実行中の担当数が 16 件未満なら非ゼロで終了する検査。

台帳は 1 行 1 担当の TSV（agent_id<TAB>issue<TAB>state）。state は running / done。
起動や完了のたびに台帳を更新し、手番を終える前にこの検査を実行する。
"""
import sys

TARGET = 16
path = sys.argv[1] if len(sys.argv) > 1 else "ledger.tsv"
running = []
with open(path, encoding="utf-8") as f:
    for line in f:
        parts = line.rstrip("\n").split("\t")
        if len(parts) == 3 and parts[2] == "running":
            running.append(parts[1])
print(f"実行中の担当: {len(running)} 件（目安 {TARGET}）")
if len(running) < TARGET:
    print(f"不足 {TARGET - len(running)} 件。同じ手番で補充すること。")
    sys.exit(1)
print("枠は満たされています。")
