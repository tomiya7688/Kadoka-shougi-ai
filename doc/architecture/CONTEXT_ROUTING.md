# コンテキストルーティング

- 状態: 現行
- 目的: 作業内容に応じて、対象ソース・テスト・文書・検証方法を最小限に絞るためのルートを示します。
- 最終確認日: 2026-12-25

> **日本語正本**: 本ページは日本語の正本（canonical document）です。

## 要約

作業に合う、最も小さいルートを使います。共有された・公開された契約や、不確実な依存関係が必要な場合にのみ、範囲を広げます。各ルートは、対象ソース、テスト、文書、検証方法を示します。

## core-state

盤面、持ち駒、SFEN、make/unmake、ハッシュ、正規化された局面状態。

- ソース: `engine/src/position.cpp` と、`engine/include/` 配下の対応するヘッダ
- テスト: `tests/core_smoke_test.cpp` と、最も近い回帰テスト
- 文書: `doc/architecture/ARCHITECTURE.md`
- 検証: 対象を絞ったテスト -> coreのテストグループ -> 公開/coreのAPIを変更する場合は全体のCTest

## move-generation

駒の動き、成り、打ち、利きの判定、合法手の絞り込み。

- ソース: `engine/src/movegen.cpp`、`engine/src/legal.cpp`、`engine/src/attack.cpp`
- テスト: `tests/movegen_test.cpp`、`tests/legal_move_test.cpp`
- 文書: `doc/specifications/MOVE_GENERATION.md`、`doc/specifications/LEGAL_MOVE_GENERATION.md`
- 検証: SFENに基づく、対象を絞った回帰局面を先に確認する

## runtime

エンジン呼び出し、指し手の受理/拒否、正規の状態の保持。

- ソース: `runtime/src/turn_runner.cpp` と `runtime/include/`
- テスト: `tests/runtime_turn_runner_test.cpp`
- 文書: `doc/specifications/ENGINE_RUNTIME.md`、`doc/architecture/ARCHITECTURE.md`
- 不変条件: エンジンの出力は、coreの合法性で検証されるまで非権威的です。

## protocol

CLI/USIと外部アダプタ。

- ソース: `protocol/`
- テスト: 存在する場合は、対応するprotocolテスト
- 文書: 関連するprotocol仕様。共通の境界が変わる場合はアーキテクチャ文書
- 検証: producerとconsumerのスモークテスト。protocolはルールを重複実装してはいけません。

## engines

具体的なAI、探索、評価、学習の実装（AI Package の境界）。

- ソース: `ai_package/`。`engines/` ディレクトリは未作成のため、AI 実装の配置は未確定です（配置の確定は [#203](https://github.com/tomiya7688/Kadoka-shougi-ai/issues/203) などの Issue に従います）。
- 境界: AI Package は Core と Runtime の公開契約だけを使います。Runtime / Core から AI Package への逆依存は持ちません（[Runtime / Core / Adapter 依存境界](RUNTIME_CORE_ADAPTER_BOUNDARY.md)）。
- 契約: エンジンのインターフェース + `SearchLimits` / `SearchResult`
- 検証: 固定SFENと、該当する場合は固定の制限・シード。広範囲の自己対局の前に、同一の入力で決定的な出力を比較する。
- 性能: 同一の入力で、探索・評価のホットパスをベンチマークする。

## tooling

学習、自己対局、データセット変換、ベンチマーク、分析。

- ソース: `tools/`
- 境界: toolingはruntimeに依存してよいが、runtimeはtoolingに依存してはいけません。
- 検証: 使い捨ての出力先、上限のあるデータセットとログ、再現可能な入力。

## build-policy

CMake、CI、チェッカー、フォーマッタ、ワンコマンドのビルドの挙動。

- ソース: `CMakeLists.txt`、`build.bat`、`.github/workflows/`、`tools/kadoka_rule_checker/`
- 検証: ルールチェッカー -> LinuxのCMake/CTest -> プラットフォームやビルドの挙動が変わる場合はWindowsの `build.bat`

## 検証範囲を広げる規則

次のいずれかが変わる場合は、検証範囲を広げます:

- engine/coreの公開API
- 合法手の意味
- runtime/共通のengine契約
- CMakeのターゲットと依存の向き
- protocolの契約
- パッケージ/配布の境界

それ以外の場合は、対象を絞った根拠を優先し、受け入れ条件が満たされた時点で止めます。

## 通常は無視するもの

- `build/`
- 生成されたモデルとデータセット
- 大きなログ
- 無関係な文書、Issue、履歴

## 簡潔な完了報告

変更された責務、動作と互換性への影響、実施した検証、関連する未検証の領域のみを記録します。
