"""完了した担当の枝に open PR が無いものを列挙する検査。

台帳の 4 列目（枝名）が `-` でなく、状態が done の行について、GitHub 上に
その枝を head とする open PR があるかを確かめる。無いものがあれば終了コード 2。
台帳の形式: agent_id、issue、state（running/done）、branch（枝名または -）。
リポジトリは環境変数 KADOKA_REPO（既定 tomiya7688/Kadoka-shougi-ai）。
"""
import json
import os
import subprocess
import sys

# 既定のリポジトリ。環境変数で上書きできる。
DEFAULT_REPO = "tomiya7688/Kadoka-shougi-ai"


def has_open_pr(repo: str, branch: str) -> bool:
    """枝を head とする open PR が 1 件以上あるかを返す。

    引数: repo（owner/name）、branch（枝名）。
    戻り値: あれば True。
    エラー: gh が失敗したら例外を上げる（確認できないものを通さないため）。
    """
    out = subprocess.run(
        ["gh", "api", f"repos/{repo}/pulls?head=tomiya7688:{branch}&state=open"],
        check=True, capture_output=True, text=True,
    ).stdout
    return len(json.loads(out)) > 0


def main() -> int:
    """台帳の完了行を調べ、PR が無い枝を標準エラーに出す。

    引数: なし（台帳の場所は環境変数 KADOKA_SLOT_LEDGER）。
    戻り値: 0 は全て PR あり、2 は PR の無い枝がある。
    副作用: 標準出力に確認結果を出す。
    補足: 担当が枝を作ったのに PR を作らない漏れを止めるための検査。
    """
    ledger = os.environ.get("KADOKA_SLOT_LEDGER", "")
    repo = os.environ.get("KADOKA_REPO", DEFAULT_REPO)
    if not ledger or not os.path.exists(ledger):
        print("台帳が無いため PR 検査ができない。", file=sys.stderr)
        return 2
    missing = []
    with open(ledger, encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 4 or parts[2] != "done" or parts[3] in ("", "-"):
                continue
            if not has_open_pr(repo, parts[3]):
                missing.append((parts[1], parts[3]))
    for issue, branch in missing:
        print(f"PR 未作成: #{issue} 枝 {branch}。PR を作ってから終えること。", file=sys.stderr)
    return 2 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
