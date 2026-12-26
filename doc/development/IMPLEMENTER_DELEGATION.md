# 実装のサブエージェント委譲の仕組みと追跡（#169）

- 状態: 現行
- 目的: 実装をサブエージェントに任せる仕組みの定義、規則の検査、完了条件の追跡の記録をまとめます。
- 最終確認日: 2026-12-26

> **日本語正本**: 本ページは日本語の正本（canonical document）です。

## 要約

主担当（対話の本体）はソースコードを直接編集せず、`implementer` 系のサブエージェントに依頼します。仕組みは次の 3 つからなります。

- エージェント定義: `.claude/agents/implementer.md`（haiku）、`implementer-sonnet.md`（sonnet）、`implementer-opus.md`（opus）。
- 拒否のフック: `.claude/hooks/delegate_impl.py` が PreToolUse で、主担当のソース編集と、モデル未指定のサブエージェント呼び出しを拒否します。
- 検査: `tools/check_implementer_delegation.py` がエージェント定義とフックの登録が規則どおりかを検査します。

Issue #169 の完了条件のうち、マージ済みと CI 成功の確認、本作業で追加した検査は済みです。クラウド環境の実機での確認は未実施です（依存は後述）。

## 仕組み

### エージェント定義

| 名前                   | モデル    | 用途                                   |
| -------------------- | ------ | ------------------------------------ |
| `implementer`        | haiku  | 基本の実装担当。通常の実装・修正・テスト追加に使う            |
| `implementer-sonnet` | sonnet | 複雑な設計や判断を伴う実装。haiku が同じ作業で2回失敗した時に使う |
| `implementer-opus`   | opus   | 特に専門的な作業や特に複雑な設計。利用者が指示した時だけ使う       |

モデルの配分は CLAUDE.md の「サブエージェントのモデル配分」に従います。

### フックの規則

`.claude/hooks/delegate_impl.py` は次の 2 つを判定します。

1. 主担当（`agent_id` が無い呼び出し）が、ソースコードの拡張子を持つファイルを `Edit`・`Write`・`NotebookEdit` で編集するのを拒否します。一時フォルダの下のファイル、利用者の `.claude` の下のファイル（worktree を除く）は除外します。
2. `Agent`・`Task` の呼び出しで、モデルが決まらないものを拒否します。`general-purpose` などの汎用の型は `model` の指定が必須です。定義ファイルがあり `model` が書かれた型は通します。

拒否は `permissionDecision: deny` の JSON として返します。環境変数 `CLAUDE_ALLOW_DIRECT_IMPL=1` は既存の逃げ道で、本ページでは変更しません。

### 登録

`.claude/settings.json` の `PreToolUse` に、`Edit|Write|NotebookEdit|Agent|Task` を対象とする `delegate_impl.py` の項目を登録します。

## 検査

- `python3 tools/check_implementer_delegation.py` は、3 件の定義の `name` と `model` が上の表どおりかを確認します。また、`settings.json` の `PreToolUse` に `delegate_impl.py` があり、`matcher` が 5 つのツール（Edit・Write・NotebookEdit・Agent・Task）をすべて覆うかを確認します。問題があれば理由を 1 行ずつ出し、終了コード 1 を返します。
- `python3 -m unittest discover -s tools -p "test_check_implementer_delegation.py"` は検査の単体テストと、実リポジトリに対する結合テストを実行します。
- `python3 -m unittest discover -s .claude/hooks -p "test_delegate_impl.py"` はフックの判定（主担当の編集拒否、サブエージェントの通過、モデル未指定の拒否）を確認します。

検査の数値（モデル名、ツール名）は、CLAUDE.md の配分と既存の定義ファイルに合わせています。新しい閾値は導入していません。

## 完了条件の追跡

| 完了条件（Issue #169）                          | 状態               | 根拠・確認方法                                                                                                 |
| ----------------------------------------- | ---------------- | ------------------------------------------------------------------------------------------------------- |
| 追加PRのCIが成功してマージされていること                    | 確認済み             | マージは `9a4fd23 Merge pull request #168`（`git log` で確認）。マージ先の commit の check-runs（build・build-test・Sanitizers（g++／clang++）・CodeQL C++解析）がすべて success です（REST API の `commits/9a4fd23/check-runs` で確認、2026-12-26）。 |
| クラウド環境の実機で、主担当の直接編集の拒否とサブエージェントの通過を確認すること | 未実施              | 依存: クラウド環境の実行（実機で主担当の `Edit` が拒否され、`implementer` の編集が通ること）。                                             |
| 定義とフック登録が規則どおりであること                       | 実装済み             | `tools/check_implementer_delegation.py` と上記の単体テスト（本 Issue #169 で追加）。                                    |
| フックの判定が規則どおりであること                         | 実装済み             | `.claude/hooks/test_delegate_impl.py`（本 Issue #169 で追加）。                                                |

## 未実装と依存

- クラウド環境の実機の確認: 依存はクラウド環境での実行です。本作業の範囲では実施していません。
- 調整の追跡: 今後の調整は、Issue #169 のコメントと本ページの表に、日付と理由を 1 行ずつ追記します。

## 関連

- [Codex ワークフロー](CODEX_WORKFLOW.md): 外部の実装担当に任せる場面の別の手順です。
- [作業単位の一括実行（設計から評価まで）](DELIVERY_WORKFLOW.md): 実装の依頼を含む作業の流れです。
- [ユーザー指示の記録](USER_DIRECTIVES.md): モデル配分などの利用者の指示の正本です。
