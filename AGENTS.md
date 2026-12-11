# Kadoka Shougi AI: agent entrypoint

作業の正本は依頼・Issue、仕様、実装とテストです。このファイルは入口だけを示します。

1. `git status --short` で未保存変更を確認し、`git fetch --prune origin` で共有先の最新情報を取得する。取得できなければ鮮度を未確認と報告し、古い基点でPRやマージを進めない。
2. Issueと公開PRを確認する。「次」では未完了PRを依存元から一件処理し、新規実装を積み増さない。各担当は基点SHA、担当範囲、編集可能なパス、確認方法を記録し、別の作業ツリーを使う。共有された未保存変更を上書きしない。
3. `AI_CONTEXT.md` → `doc/architecture/CONTEXT_ROUTING.md` → 対象のコード・仕様・テストの順で絞って読む。先に`rg --files`と`rg -n`で候補を探し、目的・対象・完了条件が分かったら探索を止める。
4. C++の新規・変更した宣言と処理には、[日本語正本](doc/development/coding-guidelines.ja.md)（全節）に従い、[英語版](doc/development/coding-guidelines.md)は補助翻訳とする。、[Json-like Comment Outs](https://github.com/tomiya7688/Json-like-comment-outs)形式の説明を付ける。
5. 実装後は自己レビュー、対象確認、PR、最終headのCI、未解決レビュー確認を経て、問題がない場合にマージする。判定と積み上げPRの順序は[PR作業手順](doc/development/PR_WORKFLOW.md)を使う。

用途別の短い案内: [作業範囲の絞り方](skills/context-scope/SKILL.md) / [PR完了手順](skills/pr-lifecycle/SKILL.md)。

## サブエージェントの使い方

- 実装（コード・テスト・スクリプトの作成と修正）は必ずサブエージェントが行う。主担当は設計・依頼文・結果の確認を受け持つ。
- 担当: `implementer`（haiku、基本）、`implementer-sonnet`（複数ファイル・込み入った不具合）、`implementer-opus`（設計をまたぐ難所。指定を許可済み）。
- 調査や長い出力の要約は読み取り専用のサブエージェントに分け、結論だけを受け取る。
- 同じファイルを複数のエージェントに同時に編集させない。サブエージェントから別のサブエージェントを起動しない。
- 返ってきた結果は、重要な点だけ主担当が原典で確認する。

