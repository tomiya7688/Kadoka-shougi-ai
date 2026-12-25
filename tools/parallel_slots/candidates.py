"""並列担当の候補を出す検査。open な非 PR Issue のうち、実行中でないものを列挙する。

除外するのは実行中（running）と完了報告済み（done）の Issue だけである。open PR・リモート枝・commit の有無・main の実装の有無は除外理由にしない。
台帳の running 行に Issue 番号がある場合だけ除外する。
使い方: python3 -I tools/parallel_slots/candidates.py <台帳 ledger.tsv> <open Issue の tsv>
"""
import sys


def running_issues(ledger_path):
    """台帳の state が running または done の Issue 番号の集合を返す。done は担当が完了を報告した Issue で、再投入しない。"""
    running = set()
    with open(ledger_path, encoding="utf-8") as f:
        for line in f:
            cols = line.rstrip("\n").split("\t")
            if len(cols) >= 3 and cols[2] in ("running", "done"):
                running.add(cols[1])
    return running


def candidates(ledger_path, issues_path):
    """open な非 PR Issue（番号\\tタイトル）のうち、実行中でないものを (番号, タイトル) の列で返す。"""
    running = running_issues(ledger_path)
    result = []
    with open(issues_path, encoding="utf-8") as f:
        for line in f:
            cols = line.rstrip("\n").split("\t", 1)
            if len(cols) == 2 and cols[0] not in running:
                result.append((cols[0], cols[1]))
    return result


def main(argv):
    """引数の台帳と Issue 一覧から候補を表示する。引数が足りない時は使い方を出して終了コード 2 を返す。"""
    if len(argv) != 3:
        print(__doc__)
        return 2
    for number, title in candidates(argv[1], argv[2]):
        print(f"{number}\t{title}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
