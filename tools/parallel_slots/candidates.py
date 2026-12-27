"""並列担当の候補を出す検査。open な非 PR Issue のうち、実行中でないものを列挙する。

除外するのは実行中（running）と完了報告済み（done）の Issue だけである。open PR・リモート枝・commit の有無・main の実装の有無は除外理由にしない。
台帳の running 行に Issue 番号がある場合だけ除外する。
使い方: python3 -I tools/parallel_slots/candidates.py <台帳 ledger.tsv> <open Issue の tsv>
"""
import sys


# {
#   "責務": { "running_issues": "台帳で実行中または完了報告済みの Issue 番号を集める" },
#   "処理": ["台帳ファイルを行ごとに読む", "タブ区切りの3列目が running または done の行を選ぶ", "2列目の Issue 番号を集合に入れる"],
#   "引数": { "ledger_path": "台帳 ledger.tsv のパス" },
#   "戻り値": { "running": "除外対象の Issue 番号の集合（文字列）" },
#   "補足": ["done は担当が完了を報告した Issue で、再投入しない"]
# }
def running_issues(ledger_path):
    # 集合を空で作る
    running = set()
    with open(ledger_path, encoding="utf-8") as f:
        for line in f:
            cols = line.rstrip("\n").split("\t")
            # 3列目が running または done の行だけを対象にする
            if len(cols) >= 3 and cols[2] in ("running", "done"):
                running.add(cols[1])
    return running


# {
#   "責務": { "candidates": "open な非 PR Issue のうち、実行中でない候補を列挙する" },
#   "処理": ["台帳から除外する Issue 番号を集める", "Issue 一覧の tsv を行ごとに読む", "除外されていない行を (番号, タイトル) として集める"],
#   "引数": { "ledger_path": "台帳 ledger.tsv のパス", "issues_path": "番号とタイトルをタブ区切りで並べた open Issue の tsv のパス" },
#   "戻り値": { "result": "(番号, タイトル) の列" },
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
            if len(cols) == 2 and cols[0] not in running:
                result.append((cols[0], cols[1]))
    return result


# {
#   "責務": { "main": "引数の台帳と Issue 一覧から候補を表示する" },
#   "処理": ["引数が3個（プログラム名を含む）か確認する", "候補を1行ずつ番号とタイトルのタブ区切りで表示する"],
#   "引数": { "argv": "sys.argv 形式の引数列（[0] はプログラム名、[1] は台帳、[2] は Issue 一覧の tsv）" },
#   "戻り値": { "code": "成功時は 0、引数不足時は 2" },
#   "エラー": { "引数不足": "使い方（モジュールの説明）を表示して終了コード 2 を返す" }
# }
def main(argv):
    # 引数が足りない時は使い方を出す
    if len(argv) != 3:
        print(__doc__)
        return 2
    for number, title in candidates(argv[1], argv[2]):
        print(f"{number}\t{title}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
