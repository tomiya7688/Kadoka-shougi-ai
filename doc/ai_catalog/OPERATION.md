# Issue カタログの運用手順

- 目的: カタログ（`doc/ai_catalog/ISSUES_*.md`）を、開いている Issue と一致させ、Issue の更新を定期的に確認します。
- 状態: 現行
- 最終確認日: 2026-12-17
- 関連: [Issue カタログ（README）](../README.md)

## 要約

- カタログは、開いている Issue の番号と一致させます。漏れ・重複・状態の未記入を `tools/check_issue_catalog.py` で検出します。
- Issue の更新は、定期的に `gh api` で日時を取り、確認日と比べて見つけます。
- 更新された Issue は、節を読み直し、完了条件・状態・確認日を直します。
- 作業用ファイルは scratchpad に置き、リポジトリにはコミットしません。

## 定期的な確認の手順

1. 開いている Issue 番号の一覧を作ります。

   ```bash
   gh api "repos/tomiya7688/Kadoka-shougi-ai/issues?state=open&per_page=100" --paginate --jq '.[] | select(.pull_request|not) | .number' > <作業用>/open-list.txt
   ```

2. Issue の更新日時を作ります。上の `gh api` と同じ URL を使い、`--jq` を次の形にします。結果から `{"番号": "更新日時"}` の JSON（例: `{"73": "2026-12-17T10:00:00Z"}`）を作ります。

   ```bash
   gh api "repos/tomiya7688/Kadoka-shougi-ai/issues?state=open&per_page=100" --paginate --jq '.[] | select(.pull_request|not) | "\(.number) \(.updated_at)"'
   ```

3. 検査を実行します。

   ```bash
   python3 tools/check_issue_catalog.py --open-list <open-list.txt> --issues-json <issues.json>
   ```

4. 「カタログに無い Issue」「更新あり」「確認日が無い」が出たら、該当 Issue の節を読み直し、完了条件・状態・確認日を直します。直したら確認日を現在の日時（UTC、時刻付き）にします。

## 注意

- 確認日は時刻付き（UTC、末尾に `Z`）で書きます。例: `- 確認日: 2026-12-17T07:20:00Z`。時刻付きなら、確認した時刻より後の更新だけを「更新あり」とします。
- 確認日を日付だけ（例: `- 確認日: 2026-12-17`）で書くと、その日の 00:00:00 UTC とみなします。そのため、同じ日に行った更新も「更新あり」として誤検出しうるので、日付だけの行は避けてください。
- 完了条件の行は、全角括弧の中に「実装場所: ...」「未実装」「テスト: なし」のいずれかを必ず書きます。書かない行は検査で問題になります。
- 作業用ファイル（`open-list.txt`、`issues.json`）は scratchpad に置き、リポジトリにはコミットしません。
