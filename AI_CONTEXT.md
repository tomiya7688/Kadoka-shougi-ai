# AI 作業の入口（AI_CONTEXT）

- 目的: AI 支援の作業で最初に読む短い入口を示します。全文書・全 Issue・生成物を先読みしないための索引です。
- 状態: 現行
- 最終確認日: 2026-12-24

## 要約

Kadoka Shougi AI の正本は、依頼または Issue、仕様、実装とテストです。この文書は入口だけを示し、詳細は各正本へのリンクで読みます。

## プロジェクト

- 名称: Kadoka Shougi AI
- 主な言語: C++20
- 目的: 権威ある将棋 Core、差し替え可能な AI エンジン、軽量な対局 Runtime、プロトコルと AI 開発ツールを提供します。

## 正本（Source of Truth）

- 構成: [設計書](doc/architecture/ARCHITECTURE.md)
- エンジンと Runtime の契約: [Engine Runtime 仕様（日本語正本）](doc/specifications/ENGINE_RUNTIME.ja.md)
- 合法手生成: [合法手生成仕様](doc/specifications/MOVE_GENERATION.md)
- 文脈と検証の経路: [文脈の経路](doc/architecture/CONTEXT_ROUTING.md)
- 文書言語と移行: [文書言語方針](doc/architecture/DOCUMENTATION_POLICY.md)
- 実装規約: [コーディング規約（日本語正本）](doc/development/coding-guidelines.ja.md)。英語版 [coding-guidelines.md](doc/development/coding-guidelines.md) は補助翻訳です。
- PR のレビューと統合: [PR 作業手順](doc/development/PR_WORKFLOW.md)
- 兄弟プロジェクトの方針: [兄弟プロジェクトとの整合](doc/architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 現在の作業: GitHub Issue または利用者の明示的な依頼
- ソースとテスト: `engine/`、`runtime/`、`protocol/`、`tests/`

## 責務の境界

Issue で確定した境界を、次の正本に従って扱います。

- **Core**: 盤面・持ち駒・合法手・終局の canonical state と裁定を所有します。AI の提案は Core の裁定を経るまで状態ではありません（[Runtime / Core / Adapter 依存境界](doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md)）。
- **Player API**: 通常のプレイヤーが見たり知ったりできる情報だけを JSON で扱います。AI 内部の情報（合法手一覧など）は含めません。不正な手は適用前に拒否し、正規の盤面と手番は変えません（[Player JSON と対局履歴 v1](doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md)）。
- **AI Package**: 権限と計算資源を manifest で宣言し、既定で拒否する隔離方針の下で別プロセスとして実行します（[manifest の権限・資源](doc/specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)、[サンドボックス実行 runner](doc/specifications/AI_PACKAGE_SANDBOXED_RUNNER.md)）。

## 入口の手順

1. 現在の作業（依頼または Issue）を読みます。
2. [CONTEXT_ROUTING](doc/architecture/CONTEXT_ROUTING.md) で対応する経路を選びます。
3. 対象のソースと対応するテストを先に読みます。
4. 影響する契約が必要とする場合だけ、詳細な仕様を読みます。
5. 目的・対象・完了条件と検証方法が決まったら、探索を止めます。

## 重要な不変条件

- エンジンと Core が、将棋の合法性と状態を所有します。
- AI やエンジンの出力は提案です。Runtime と Core が検証してから状態を変えます。
- 強さより正しさを優先します。
- Runtime は小さく保ち、学習・解析・変換ツールに依存させません。
- 再現性のため、エンジンのテストとベンチマークは固定の局面・seed・上限を優先します。
- Protocol と UI は命令を変換するだけで、第二の規則実装を持ちません。
- ホットパスの最適化は、公開境界と正しさを保つ場合に許します。

## 通常は読まないもの

- `build/`
- 生成されたモデルとデータの出力
- 大きなログ
- 無関係な Issue と履歴
- 結果が分かった後の成功した検証ログ

## 検証

広い変更や共有部分の変更では、次を使います。

```text
python tools/kadoka_rule_checker/script/kadoka_rule_checker.py .
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

ルールや Runtime の局所的な変更では、先に対象のテストを実行します。Core・公開境界・ビルド契約の変更では範囲を広げます。

## 作業の約束

- 先に検索し、次に読みます。
- 要約は索引であり、ソースと仕様の代わりにはなりません。
- 無関係なリファクタリングを、同じ作業に混ぜません。
- 確認していない領域は、報告で未検証と明記します。無関係なコードを読んで空白を埋めません。
