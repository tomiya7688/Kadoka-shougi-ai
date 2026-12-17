# Kadoka AI Issue カタログ（73〜6）

- 目的: この範囲の Issue が求める AI と基盤を、設計書と実装場所から追えるようにする。
- 状態: 作成中
- 最終確認日: 2026-12-17

## 要約

- 対象は 47 件（#73〜#38 の 36 件、#36・#24・#22・#16・#15・#14・#11・#10・#9・#8・#6 の 11 件）です。
- 分類の内訳は、強さ 8 件、強さ＋別の目的 1 件、強さ以外 1 件、基盤・ツール 35 件、判断不能 2 件です。
- 実装場所を 1 件以上確認できたのは 43 件です。コード参照が見つからず「未実装（コード参照なし）」としたのは 4 件（#72、#69、#52、#15）です。
- 実装場所が確認できても、完了条件の多くは [ ] のままです。[x] は存在確認に基づき、仕様の完全性までは保証しません。

## 見方

- 分類の意味:
  - 強さ: 本文が、着手や評価を通じて対局の強さ（防御性能を含む）に直結する部品を求めるもの。
  - 強さ＋別の目的: 強さに加えて、本文が別の目的（決定論・再現性など）を明記しているもの。
  - 強さ以外: 本文が強さを目的にしていないもの（多様性の測定など）。
  - 基盤・ツール: 学習データ、モデル管理、パッケージ、対局基盤など、AI の強さを直接の目的としない部品。
  - 判断不能: 本文から目的を決められないもの。根拠を各 Issue に書きます。
- 実装漏れチェック:
  - [x] は、完了条件に対応する実装場所（ファイル、クラス、関数名）をリポジトリで確認できたことを示します。
  - [ ] は、実装場所を確認できない、または未実装であることを示します。
  - 「テスト: なし」は、その条件に対応するテストファイルを確認できなかったことを示します。
- 設計書の「未作成」は、関連する doc/ 配下の文書が見つからなかったことを示します。
- 実装場所の確認は、`rg -l "#N\b" tools tests engine --glob '!doc/**'` と、本文の主要語による rg 検索で行いました。コード中に Issue 番号を明記していたのは #64 のみでした。

## Issue 一覧

### #73 賢者メリースライム: ML / handcrafted evaluation Score Fusionを実装する

- ラベル: P0
- 分類: 強さ（対局で手を選ぶ目的。#428 の分類に合わせて補正）
- 目的（本文より）: 「ML評価と手書き評価関数を候補手スコアへ統合する交換可能なFusionを実装する。」
- 完了条件（本文より）:
  - fusion I/F
  - weighted reference
  - tests
- 設計書: [SCORE_FUSION_V1](../training/SCORE_FUSION_V1.md)
- 実装場所: tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp、tools/score_fusion/src/score_fusion.cpp（ScoreFusion、WeightedFusion）、tests/score_fusion_test.cpp
- 実装漏れチェック:
  - [x] fusion I/F（tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp / テスト: あり）
  - [x] weighted reference（tools/score_fusion/src/score_fusion.cpp の WeightedFusion / テスト: あり）
  - [x] tests（tests/score_fusion_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/73

### #72 かたいやつ: 防御性能Metrics v1を実装する

- ラベル: P1
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「勝率以外の防御性能を評価できるmetricsを実装する。」
- 完了条件（本文より）:
  - 3+ metrics
  - aggregate report
  - tests
- 設計書: 未作成（かたいやつ専用の文書は doc/ 配下に見つからず。関連: [MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)）
- 実装場所: 未実装（コード参照なし）
- 実装漏れチェック:
  - [ ] 3+ metrics（実装場所なし / テスト: なし）
  - [ ] aggregate report（実装場所なし / テスト: なし）
  - [ ] tests（実装場所なし / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/72

### #71 かたいやつ: false negative / false positive収集器を実装する

- ラベル: P0
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「安全判定と後続評価結果の不一致を再学習候補として記録する。」
- 完了条件（本文より）:
  - collector
  - thresholds
  - tests
- 設計書: [MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)
- 実装場所: tools/mistake_collector/include/kadoka/mining/mistake_collector.hpp、tools/mistake_collector/src/mistake_collector.cpp（collect_mistakes、MistakeThresholds）、tests/kadoka_mistake_collector_test.cpp
- 実装漏れチェック:
  - [x] collector（tools/mistake_collector/src/mistake_collector.cpp / テスト: あり）
  - [x] thresholds（MistakeThresholds、min_confidence の検査 / テスト: あり）
  - [x] tests（tests/kadoka_mistake_collector_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/71

### #70 かたいやつ: 専用Dataset Recipeを追加する

- ラベル: P1
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「blunder/punished/king-safety/collapse等を重視する「かたいやつ」用Recipeを定義する。」
- 完了条件（本文より）:
  - default recipe
  - configurable weights
  - tests
- 設計書: [TRAINING_RECIPE_V1](../training/TRAINING_RECIPE_V1.md)、[DATASET_RECIPE_RESOLVER](../specifications/DATASET_RECIPE_RESOLVER.md)
- 実装場所: tools/training_recipe/include/kadoka/training/training_recipe.hpp、tools/training_recipe/src/training_recipe.cpp、tools/dataset_registry/src/dataset_recipe_resolver.cpp（いずれも汎用部品。かたいやつ専用の定義は確認できず）
- 実装漏れチェック:
  - [ ] default recipe（かたいやつ用の既定 Recipe は確認できず / テスト: なし）
  - [x] configurable weights（DatasetRecipeWeight、汎用 / テスト: あり）
  - [x] tests（tests/training_recipe_test.cpp、tests/dataset_recipe_resolver_test.cpp。汎用部品のテスト）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/70

### #69 公式モデル: Self-play→Train→Evaluate→Promote Runnerを実装する

- ラベル: P0
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「既存コンポーネントを接続し公式モデル1世代の自動更新フローを実行する。」
- 完了条件（本文より）:
  - one-generation runner
  - failure/resume
  - integration test
- 設計書: 未作成（関連: [CHAMPION_GATE](../specifications/CHAMPION_GATE.md)）
- 実装場所: 未実装（コード参照なし。公式モデル用の Runner は確認できず。tools/user_model_e2e/src/pipeline.cpp は個人モデルの E2E であり、本 Issue の Runner ではないことを確認）
- 実装漏れチェック:
  - [ ] one-generation runner（実装場所なし / テスト: なし）
  - [ ] failure/resume（実装場所なし / テスト: なし）
  - [ ] integration test（実装場所なし / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/69

### #68 Dataset Pool: リーグ多様性Metrics v1を実装する

- ラベル: P2
- 分類: 強さ以外（本文が「AI群が同じ挙動へ収束していないか測定する」ことを目的とし、Auto Tuning への feedback を非対象としているため）
- 目的（本文より）: 「AI群が同じ挙動へ収束していないか測定するmetricsを実装する。」
- 完了条件（本文より）:
  - 2+ metrics
  - report
  - tests
- 設計書: [LEAGUE_DIVERSITY_METRICS](../specifications/LEAGUE_DIVERSITY_METRICS.md)
- 実装場所: tools/dataset_registry/include/kadoka/dataset/league_diversity_metrics.hpp、tools/dataset_registry/src/league_diversity_metrics.cpp（LeagueDiversityMetrics）、tests/league_diversity_metrics_test.cpp
- 実装漏れチェック:
  - [x] 2+ metrics（LeagueDiversityMetrics の指標構造体 / テスト: あり。個別の指標名は未照合）
  - [x] report（LeagueDiversityMetrics の内訳 / テスト: あり）
  - [x] tests（tests/league_diversity_metrics_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/68

### #67 AI作成ツール: Pipeline Manifestと再実行Orchestratorを実装する

- ラベル: P2
- 分類: 基盤・ツール（構成を manifest で保存し再実行するため）
- 目的（本文より）: 「Parser→Preprocess→Split→Trainer→Selectorの構成をmanifestで保存し再実行できるようにする。」
- 完了条件（本文より）:
  - manifest
  - sequential runner
  - reproducibility test
- 設計書: 未作成（関連: [TRAINER_V1](../training/TRAINER_V1.md)）
- 実装場所: tools/user_model_e2e/src/pipeline.cpp（PipelineStep、PipelineResult）、tools/kadoka_best/src/manifest.cpp（関連。本 Issue の構成 manifest とは別構成）
- 実装漏れチェック:
  - [ ] manifest（Parser→Selector の構成を保存する manifest は確認できず / テスト: なし）
  - [x] sequential runner（tools/user_model_e2e/src/pipeline.cpp の PipelineStep / テスト: なし）
  - [ ] reproducibility test（実装場所なし / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/67

### #66 学習基盤: Training Template Registryを実装する

- ラベル: P1
- 分類: 基盤・ツール（学習方式をテンプレートとして登録・列挙するため）
- 目的（本文より）: 「TD/教師あり/Policy-Value等の学習方式をテンプレートとして登録・列挙するRegistryを実装する。」
- 完了条件（本文より）:
  - registry
  - template metadata
  - reference templates
  - tests
- 設計書: [TRAINING_TEMPLATE_REGISTRY](../specifications/TRAINING_TEMPLATE_REGISTRY.md)、[TRAINER_V1](../training/TRAINER_V1.md)
- 実装場所: tools/training_recipe/include/kadoka/training/training_template_registry.hpp、tools/training_recipe/src/training_template_registry.cpp、tools/training_recipe/src/training_template_json.cpp、tools/training_recipe/src/training_template_validation.cpp（reference_training_templates を含む）、tests/training_template_registry_test.cpp
- 実装漏れチェック:
  - [x] registry（TrainingTemplateRegistry / テスト: あり）
  - [x] template metadata（TrainingTemplate、HardwareHints / テスト: あり）
  - [x] reference templates（reference_training_templates / テスト: あり）
  - [x] tests（tests/training_template_registry_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/66

### #65 Script Player transportを実装する

- ラベル: P2
- 分類: 基盤・ツール（Game-facing Player API を script runtime へ接続する transport のため）
- 目的（本文より）: 「Game-facing Player API v1 をscript runtime adapterへ接続する。」
- 完了条件（本文より）:
  - Script Player transport
  - #84準拠
  - error mapping
  - tests
- 設計書: [PLAYER_JSON_AND_GAME_HISTORY](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)。本文の #84 の文書は確認できず。
- 実装場所: runtime/include/kadoka/runtime/process_ai_backend.hpp、runtime/src/process_ai_backend.cpp（script AI を含む外部プロセスの汎用 transport。Script 専用経路は未確認）、runtime/src/player_api.cpp（PlayerAction）、tests/process_ai_backend_test.cpp、tests/player_api_test.cpp
- 実装漏れチェック:
  - [ ] Script Player transport（Script 専用の経路は確認できず。汎用 transport のみ / テスト: 汎用のみ）
  - [ ] #84準拠（#84 の文書・コードは確認できず / テスト: なし）
  - [ ] error mapping（Script 向けの対応は確認できず / テスト: なし）
  - [ ] tests（Script 専用のテストなし / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/65

### #64 Model Hub: Security拒否理由と要求権限表示APIを実装する

- ラベル: P1
- 分類: 基盤・ツール（起動拒否の理由を利用者と機械の両方に返す API のため）
- 目的（本文より）: 「起動拒否時に「何を要求し、何が拒否されたか」を人間向け・機械向け双方で返す。」
- 完了条件（本文より）:
  - structured response
  - formatter
  - tests
- 設計書: [MODEL_HUB_SECURITY_VIEW](../specifications/MODEL_HUB_SECURITY_VIEW.md)、[MODEL_HUB_PACKAGE_DETAIL](../specifications/MODEL_HUB_PACKAGE_DETAIL.md)、[MODEL_HUB_SECURITY_PROFILE](../specifications/MODEL_HUB_SECURITY_PROFILE.md)
- 実装場所: tools/model_registry/include/kadoka/model_registry/security_view.hpp、tools/model_registry/src/security_view.cpp（format_security_view）、tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp、tools/model_registry/src/model_hub_package_detail.cpp（#64 の参照を含む）
- 実装漏れチェック:
  - [x] structured response（SecurityView、PackageDetailView / テスト: あり）
  - [x] formatter（format_security_view / テスト: あり）
  - [x] tests（tests/model_hub_security_view_test.cpp、tests/model_hub_package_detail_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/64

### #63 AI Package: Sandboxed AI Runner process coreを実装する

- ラベル: P1
- 分類: 基盤・ツール（AI Package をゲーム本体と別プロセスで起動する Runner のため）
- 目的（本文より）: 「AI Packageをゲーム本体と別プロセスで起動するRunner coreを実装する。」
- 完了条件（本文より）:
  - isolated process runner
  - crash isolation
  - timeout
  - tests
- 設計書: [AI_PACKAGE_SANDBOXED_RUNNER](../specifications/AI_PACKAGE_SANDBOXED_RUNNER.md)、[AI_PACKAGE_SANDBOX_BACKEND](../specifications/AI_PACKAGE_SANDBOX_BACKEND.md)
- 実装場所: ai_package/include/kadoka/ai_package/sandboxed_runner.hpp、ai_package/src/sandboxed_runner.cpp（SandboxedRunner）、ai_package/include/kadoka/ai_package/posix_process_launcher.hpp、ai_package/src/posix_process_launcher.cpp、ai_package/src/sandbox_backend.cpp
- 実装漏れチェック:
  - [x] isolated process runner（SandboxedRunner、PosixProcessLauncher / テスト: あり）
  - [ ] crash isolation（クラッシュ時の分離を検査するテストは確認できず / テスト: 確認できず）
  - [x] timeout（tests/ai_package_sandboxed_runner_test.cpp の timeout 設定 / テスト: あり）
  - [x] tests（tests/ai_package_sandboxed_runner_test.cpp、tests/posix_process_launcher_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/63

### #62 AI Package: archive / hash / path の静的Integrity Checkerを実装する

- ラベル: P1
- 分類: 基盤・ツール（package install 時の静的な整合性・危険 path の検査のため）
- 目的（本文より）: 「package install時に静的な整合性・危険pathを検査する。」
- 完了条件（本文より）:
  - checker
  - structured findings
  - malicious fixtures
  - tests
- 設計書: [AI_PACKAGE_INTEGRITY_CHECKER](../specifications/AI_PACKAGE_INTEGRITY_CHECKER.md)
- 実装場所: ai_package/include/kadoka/ai_package/integrity_checker.hpp、ai_package/src/integrity_checker.cpp（IntegrityFindingCode、IntegritySeverity）、tests/fixtures/integrity（fixture ディレクトリ）
- 実装漏れチェック:
  - [x] checker（ai_package/src/integrity_checker.cpp / テスト: あり）
  - [x] structured findings（IntegrityFindingCode、IntegritySeverity / テスト: あり）
  - [x] malicious fixtures（tests/fixtures/integrity。悪性例の内容は未照合 / テスト: あり）
  - [x] tests（tests/ai_package_integrity_checker_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/62

### #61 AI Package: manifest権限・resource schema v1を実装する

- ラベル: P1
- 分類: 基盤・ツール（Security Checker が読む要求権限と resource の宣言のため）
- 目的（本文より）: 「Security Checkerが読むAI Package側の要求権限・resource宣言をmanifestへ追加する。」
- 完了条件（本文より）:
  - schema
  - validation
  - round-trip tests
- 設計書: [AI_PACKAGE_MANIFEST_PERMISSIONS](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)
- 実装場所: ai_package/include/kadoka/ai_package/manifest_permissions.hpp（PermissionKind、ResourceKind）、ai_package/src/manifest_permissions.cpp（ManifestIssueCode）
- 実装漏れチェック:
  - [x] schema（PermissionKind、ResourceKind / テスト: あり）
  - [x] validation（ManifestIssueCode、ManifestPermissionsError / テスト: あり）
  - [ ] round-trip tests（round-trip の検査は tests/ai_package_manifest_permissions_test.cpp で確認できず / テスト: 確認できず）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/61

### #60 兄弟プロジェクト: 手法移植時のprovenance / license記録形式を追加する

- ラベル: P2
- 分類: 基盤・ツール（他プロジェクトから手法を移植する際の出典と license を記録する形式のため）
- 目的（本文より）: 「Othello/Tetris/外部研究から手法を移植する際の出典・license・差分を記録する形式を実装する。」
- 完了条件（本文より）:
  - record schema/template
  - doc location
  - example record
- 設計書: [METHOD_PORTING_PROVENANCE](../architecture/METHOD_PORTING_PROVENANCE.md)（本 Issue の成果物そのもの）
- 実装場所: doc/architecture/METHOD_PORTING_PROVENANCE.md（記録テンプレート節と記入例節）。コードは対象外。
- 実装漏れチェック:
  - [x] record schema/template（doc/architecture/METHOD_PORTING_PROVENANCE.md の記録テンプレート節 / テスト: なし）
  - [x] doc location（doc/architecture/METHOD_PORTING_PROVENANCE.md / テスト: なし）
  - [x] example record（同文書の記入例節 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/60

### #59 兄弟プロジェクト: Runtime / Core / Adapter依存境界を将棋側docへ固定する

- ラベル: P2
- 分類: 基盤・ツール（兄弟プロジェクトで共有する依存原則を、将棋側の具体的な依存ルールとして文書化するため）
- 目的（本文より）: 「兄弟プロジェクトで共有するRuntime/Core/Adapterの依存原則を将棋側で具体的な依存ルールとして文書化する。」
- 完了条件（本文より）:
  - dependency matrix
  - forbidden dependency examples
  - current treeとの対応
  - doc/architecture
- 設計書: [RUNTIME_CORE_ADAPTER_BOUNDARY](../architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md)（本 Issue の成果物そのもの）、[SIBLING_PROJECT_ALIGNMENT](../architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 実装場所: doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md（禁止する依存・迂回例の節を確認）
- 実装漏れチェック:
  - [ ] dependency matrix（依存マトリクスの節は確認できず / テスト: なし）
  - [x] forbidden dependency examples（「禁止する依存・迂回例」の節 / テスト: なし）
  - [ ] current treeとの対応（現行ツリーとの対応節は確認できず / テスト: なし）
  - [x] doc/architecture（doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/59

### #58 湯のみコウモリ: 経路付き学習Sample形式とexporterを実装する

- ラベル: P0
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「PathHistoryを失わずDataset Poolへ保存できる学習sample形式を実装する。」
- 完了条件（本文より）:
  - sample schema
  - exporter
  - round-trip tests
- 設計書: [TRAINING_SAMPLE_V1](../training/TRAINING_SAMPLE_V1.md)、[PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)
- 実装場所: tools/training_sample/include/kadoka/training_sample/training_sample.hpp、tools/training_sample/src/training_sample.cpp（TrainingSample）、ai_package/include/kadoka/ai_package/path_history.hpp、ai_package/src/path_history.cpp（PathHistory）
- 実装漏れチェック:
  - [x] sample schema（TrainingSample、schema_version と history_format_version / テスト: あり）
  - [ ] exporter（export 処理は確認できず / テスト: 確認できず）
  - [x] round-trip tests（tests/training_sample_test.cpp の test_round_trip）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/58

### #57 湯のみコウモリ: Path-aware candidate evaluator最小実装を作る

- ラベル: P1
- 分類: 強さ（対局で手を選ぶ目的。#428 の分類に合わせて補正）
- 目的（本文より）: 「current position + PathHistoryを入力に候補手評価を返す最小モデル境界を実装する。」
- 完了条件（本文より）:
  - evaluator
  - path input
  - fallback
  - tests
- 設計書: [PATH_HISTORY_V1](../ai/mine_learning/PATH_HISTORY_V1.md)、[TRAINER_V1](../training/TRAINER_V1.md)（history_aware の KeyMode を含む）
- 実装場所: ai_package/src/path_history.cpp（PathHistory。評価器本体は未確認）、tools/trainer_v1/src/trainer_v1.cpp（history_aware の KeyMode。評価器ではない）
- 実装漏れチェック:
  - [ ] evaluator（候補手評価器の実装は確認できず / テスト: なし）
  - [ ] path input（PathHistory を評価器へ入力する経路は確認できず / テスト: なし）
  - [ ] fallback（empty-model fallback は確認できず / テスト: なし）
  - [ ] tests（評価器用のテストは確認できず。tests/path_history_test.cpp は履歴保持の検査 / テスト: 評価器用なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57

### #56 賢者メリースライム: time / con / inf 推論停止Policyを実装する

- ラベル: P1
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「time limit・convergence・full inferenceの停止条件を共通化する。」
- 完了条件（本文より）:
  - 3 modes
  - cancellation
  - tests
- 設計書: [AI_PACKAGE_INFERENCE_STOP_POLICY](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)、[ALPHA_BETA_SEARCH_V1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)
- 実装場所: ai_package/include/kadoka/ai_package/inference_stop_policy.hpp、ai_package/src/inference_stop_policy.cpp（TimeStopEvaluator、ConfidenceStopEvaluator、InferenceCountStopEvaluator）、tests/ai_package_inference_stop_policy_test.cpp
- 実装漏れチェック:
  - [x] 3 modes（time / confidence / inference count の各 StopEvaluator / テスト: あり）
  - [ ] cancellation（cancel の処理は確認できず / テスト: 確認できず）
  - [x] tests（tests/ai_package_inference_stop_policy_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/56

### #55 賢者メリースライム: 評価値近似候補Randomizerを実装する

- ラベル: P1
- 分類: 判断不能（本文は「評価値が閾値内の近似候補だけにランダム性を適用する」と書くのみで、強さのためか多様性のためか等の目的が書かれていないため）
- 目的（本文より）: 「評価値が閾値内の近似候補だけにランダム性を適用する。」
- 完了条件（本文より）:
  - randomizer component
  - zero mode
  - seed replay
  - tests
- 設計書: [MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)
- 実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp、tools/move_selector/src/move_selector.cpp（NearBestRandomizer）、tests/move_selector_test.cpp
- 実装漏れチェック:
  - [x] randomizer component（NearBestRandomizer / テスト: あり）
  - [ ] zero mode（rate 0 の場合の挙動は未照合 / テスト: 確認できず）
  - [x] seed replay（NearBestRandomizer の seed 引数 / テスト: あり）
  - [x] tests（tests/move_selector_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/55

### #54 かたいやつ: worst-case / CVaR Risk Search Strategyを実装する

- ラベル: P1
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「平均値より厳しい応手を重視するrisk-aware探索を交換可能にする。」
- 完了条件（本文より）:
  - strategy I/F
  - 2 strategies
  - tests
- 設計書: [RISK_SEARCH_STRATEGY_V1](../training/RISK_SEARCH_STRATEGY_V1.md)
- 実装場所: tools/risk_search/include/kadoka/risk_search/risk_search_strategy.hpp、tools/risk_search/src/risk_search_strategy.cpp（RiskSearchStrategy、WorstCaseStrategy、CvarStrategy）
- 実装漏れチェック:
  - [x] strategy I/F（RiskSearchStrategy / テスト: あり）
  - [x] 2 strategies（WorstCaseStrategy、CvarStrategy / テスト: あり）
  - [x] tests（tests/risk_search_strategy_test.cpp）
- 注記: 本文の「BadMoveEvaluator接続」は #15 が未実装のため確認できません。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/54

### #53 かたいやつ: n-step collapse blame assignmentを実装する

- ラベル: P0
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「数手後の大崩壊から原因候補手へ遡ってblameを付与する。」
- 完了条件（本文より）:
  - blame assignment
  - configurable horizon
  - tests
- 設計書: [BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)
- 実装場所: tools/blame/include/kadoka/blame/blame_assignment.hpp、tools/blame/src/blame_assignment.cpp（BlameConfig、BlameResult）、tests/kadoka_blame_test.cpp
- 実装漏れチェック:
  - [x] blame assignment（BlameResult / テスト: あり）
  - [x] configurable horizon（config.horizon の検査 / テスト: あり）
  - [x] tests（tests/kadoka_blame_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/53

### #52 かたいやつ: 悪手ラベル生成器v1を実装する

- ラベル: P0
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「評価急落・駒損・王安全度低下等から悪手教師候補を生成する。」
- 完了条件（本文より）:
  - label generator v1
  - threshold config
  - tests
- 設計書: 未作成（関連: [MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)、[BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)）
- 実装場所: 未実装（コード参照なし。評価急落・駒損・王安全度低下からの教師生成は確認できず）
- 実装漏れチェック:
  - [ ] label generator v1（実装場所なし / テスト: なし）
  - [ ] threshold config（実装場所なし / テスト: なし）
  - [ ] tests（実装場所なし / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/52

### #51 公式モデル: Auto Tuning Strategy共通I/Fを実装する

- ラベル: P2
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「探索・Dataset source weight等のハイパーパラメータ候補を生成する交換可能なAuto Tuning境界を実装する。」
- 完了条件（本文より）:
  - strategy I/F
  - reference implementation
  - deterministic tests
- 設計書: [AUTO_TUNING_STRATEGY_V1](../training/AUTO_TUNING_STRATEGY_V1.md)
- 実装場所: tools/auto_tuning/include/kadoka/tuning/auto_tuning.hpp、tools/auto_tuning/src/auto_tuning.cpp（TuningStrategy、GridSearchStrategy、RandomSearchStrategy）、tests/kadoka_auto_tuning_test.cpp
- 実装漏れチェック:
  - [x] strategy I/F（TuningStrategy / テスト: あり）
  - [x] reference implementation（GridSearchStrategy、RandomSearchStrategy / テスト: あり）
  - [x] deterministic tests（tests/kadoka_auto_tuning_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/51

### #50 公式モデル: Champion / Candidate 評価ゲートを実装する

- ラベル: P1
- 分類: 基盤・ツール（AI 本体ではなく部品。#428 の分類に合わせて補正）
- 目的（本文より）: 「公式モデルを無条件更新せず、CandidateをChampionとの評価結果で昇格判定する。」
- 完了条件（本文より）:
  - gate API
  - configurable promotion rule
  - history persistence
  - tests
- 設計書: [CHAMPION_GATE](../specifications/CHAMPION_GATE.md)
- 実装場所: tools/kadoka_best/include/kadoka/best/champion_gate.hpp、tools/kadoka_best/src/champion_gate.cpp（GateDecision、GatePolicy、serialize_champion_gate_history）、tests/champion_gate_test.cpp
- 実装漏れチェック:
  - [x] gate API（GateDecision、GatePolicy / テスト: あり）
  - [x] configurable promotion rule（GatePolicy / テスト: あり）
  - [x] history persistence（serialize_champion_gate_history / テスト: あり）
  - [x] tests（tests/champion_gate_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/50

### #49 Dataset Pool: raw datasetから派生Datasetを生成するTransformer I/Fを実装する

- ラベル: P1
- 分類: 基盤・ツール（raw dataset から派生 dataset を作る共通境界のため）
- 目的（本文より）: 「同じraw dataからtactical/endgame/rare等の派生Datasetを作る共通境界を実装する。」
- 完了条件（本文より）:
  - transformer
  - parent provenance
  - reference implementation
  - tests
- 設計書: [DATASET_TRANSFORMER](../specifications/DATASET_TRANSFORMER.md)
- 実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_transformer.hpp、tools/dataset_registry/src/dataset_transformer.cpp（DatasetTransformer、DedupeByKeyTransformer、FieldFilterTransformer）、tools/dataset_registry/include/kadoka/dataset/dataset_registry.hpp（parent_dataset_id）
- 実装漏れチェック:
  - [x] transformer（DatasetTransformer / テスト: あり）
  - [x] parent provenance（parent_dataset_id / テスト: あり）
  - [x] reference implementation（DedupeByKeyTransformer、FieldFilterTransformer / テスト: あり）
  - [x] tests（tests/dataset_transformer_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/49

### #48 Dataset Pool: Dataset Recipe Resolverを実装する

- ラベル: P1
- 分類: 基盤・ツール（複数 Dataset ID と混合比から学習用入力を構成するため）
- 目的（本文より）: 「複数Dataset IDと混合比から学習用入力ストリームを構成する。」
- 完了条件（本文より）:
  - resolver
  - weighted selection
  - deterministic tests
- 設計書: [DATASET_RECIPE_RESOLVER](../specifications/DATASET_RECIPE_RESOLVER.md)、[DATASET_REGISTRY_V1](../training/DATASET_REGISTRY_V1.md)
- 実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_recipe_resolver.hpp、tools/dataset_registry/src/dataset_recipe_resolver.cpp（DatasetResolveResult、sum_weights）、tests/dataset_recipe_resolver_test.cpp
- 実装漏れチェック:
  - [x] resolver（DatasetResolveResult / テスト: あり）
  - [x] weighted selection（DatasetRecipeWeight、sum_weights / テスト: あり）
  - [x] deterministic tests（tests/dataset_recipe_resolver_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/48

### #47 Tuned Tree: 探索ログをKadoka Best教師候補形式へ出力する

- ラベル: P1
- 分類: 基盤・ツール（探索過程を学習資産として保存する exporter のため）
- 目的（本文より）: 「探索過程を学習資産として保存できるexporterを実装する。」
- 完了条件（本文より）:
  - exporter
  - provenance
  - schema tests
- 設計書: [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)、[KADOKA_BEST_MANIFEST_V1](../ai/KADOKA_BEST_MANIFEST_V1.md)
- 実装場所: tools/pure_tree/src/pure_tree.cpp（PureTree、PureTreeNode。exporter は未確認）、tests/pure_tree_test.cpp
- 実装漏れチェック:
  - [ ] exporter（export 処理は確認できず / テスト: exporter 用なし）
  - [ ] provenance（確認できず / テスト: なし）
  - [ ] schema tests（確認できず / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/47

### #46 Tuned Tree: source別統計をノード/エッジへ保持する

- ラベル: P1
- 分類: 基盤・ツール（self / league / external / human の統計を混同せず保持するため）
- 目的（本文より）: 「self / league / external / human等の統計を混同せず保持する。」
- 完了条件（本文より）:
  - source-separated stats
  - aggregate API
  - persistence
  - tests
- 設計書: [PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)、[TREE_SEARCH_STRATEGY_V1](../training/TREE_SEARCH_STRATEGY_V1.md)
- 実装場所: tools/pure_tree/include/kadoka/pure_tree/（PureTreeNode、PureTreeEdge、ChildStats）。source 区分の統計は未確認
- 実装漏れチェック:
  - [ ] source-separated stats（source 区分の統計は確認できず / テスト: なし）
  - [ ] aggregate API（確認できず / テスト: なし）
  - [ ] persistence（確認できず / テスト: なし）
  - [ ] tests（本 Issue 用のテストは確認できず / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/46

### #45 Tuned Tree: UCT/PUCT交換可能な探索Strategy I/Fを実装する

- ラベル: P1
- 分類: 強さ（Pure Tree 上で探索戦略を交換する境界のため）
- 目的（本文より）: 「Pure Tree上で探索戦略を交換できるTuned Treeの探索境界を実装する。」
- 完了条件（本文より）:
  - strategy I/F
  - UCT reference
  - tests
- 設計書: [TREE_SEARCH_STRATEGY_V1](../training/TREE_SEARCH_STRATEGY_V1.md)、[PURE_TREE_V1](../ai/tree/PURE_TREE_V1.md)
- 実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp、tools/tree_strategy/src/tree_search_strategy.cpp（TreeSearchStrategy、UctStrategy、PuctStrategy）、tests/tree_search_strategy_test.cpp
- 実装漏れチェック:
  - [x] strategy I/F（TreeSearchStrategy / テスト: あり）
  - [x] UCT reference（UctStrategy / テスト: あり）
  - [x] tests（tests/tree_search_strategy_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/45

### #44 AI作成ツール: Move Selector共通I/Fを実装する

- ラベル: P1
- 分類: 強さ（学習出力を着手へ変換する Selector のため）
- 目的（本文より）: 「学習出力から着手へ変換するSelectorを差し替え可能にする。」
- 完了条件（本文より）:
  - Selector I/F
  - 2実装
  - deterministic tests
- 設計書: [MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)
- 実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp、tools/move_selector/src/move_selector.cpp（MoveSelector、ArgmaxSelector、TopKSelector、NearBestRandomizer、FallbackSelector）、tests/move_selector_test.cpp
- 実装漏れチェック:
  - [x] Selector I/F（MoveSelector / テスト: あり）
  - [x] 2実装（ArgmaxSelector、TopKSelector / テスト: あり）
  - [x] deterministic tests（tests/move_selector_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/44

### #43 AI作成ツール: Trainer共通I/Fとreference trainerを実装する

- ラベル: P1
- 分類: 基盤・ツール（学習方式を差し替え可能にする Trainer 境界のため）
- 目的（本文より）: 「学習方式を差し替え可能にするTrainer境界を実装する。」
- 完了条件（本文より）:
  - Trainer I/F
  - config
  - reference implementation
  - tests
- 設計書: [TRAINER_V1](../training/TRAINER_V1.md)、[REFERENCE_TRAINER_V1](../training/REFERENCE_TRAINER_V1.md)
- 実装場所: tools/reference_trainer/include/kadoka/training/reference_trainer.hpp、tools/reference_trainer/src/reference_trainer.cpp（Trainer、ReferenceTrainerConfig）、tests/reference_trainer_test.cpp
- 実装漏れチェック:
  - [x] Trainer I/F（Trainer / テスト: あり）
  - [x] config（ReferenceTrainerConfig / テスト: あり）
  - [x] reference implementation（tools/reference_trainer/src/reference_trainer.cpp / テスト: あり）
  - [x] tests（tests/reference_trainer_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43

### #42 AI作成ツール: train/validation/test 分割器を実装する

- ラベル: P1
- 分類: 基盤・ツール（前処理済み record を再現可能に分割するため）
- 目的（本文より）: 「前処理済みrecordを再現可能にtrain/validation/testへ分割する。」
- 完了条件（本文より）:
  - splitter API
  - leakage guard
  - deterministic tests
- 設計書: [DATASET_SPLITTER_V1](../training/DATASET_SPLITTER_V1.md)
- 実装場所: tools/dataset_split/src/dataset_splitter.cpp（split_by_game、SplitPolicy、SplitResult）、tests/kadoka_dataset_splitter_test.cpp
- 実装漏れチェック:
  - [x] splitter API（split_by_game / テスト: あり）
  - [x] leakage guard（game_id 単位の分割 / テスト: あり）
  - [x] deterministic tests（tests/kadoka_dataset_splitter_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/42

### #41 AI作成ツール: 前処理Pipeline v1を実装する

- ラベル: P1
- 分類: 基盤・ツール（ParsedRecord を学習用 record へ変換する前処理のため）
- 目的（本文より）: 「ParsedRecordを学習用recordへ変換する前処理pipelineを実装する。」
- 完了条件（本文より）:
  - composable preprocessors
  - config round-trip
  - tests
- 設計書: [TRAINING_PARSER_V1](../training/TRAINING_PARSER_V1.md)、[DATASET_TRANSFORMER](../specifications/DATASET_TRANSFORMER.md)
- 実装場所: tools/dataset_registry/src/dataset_transformer.cpp（DatasetTransformerPipeline、DedupeByKeyTransformer）。invalid 除外と手番正規化は未確認。
- 実装漏れチェック:
  - [x] composable preprocessors（DatasetTransformerPipeline / テスト: あり）
  - [ ] config round-trip（確認できず / テスト: なし）
  - [x] tests（tests/dataset_transformer_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/41

### #40 Model Hub: モデルdownload / hash検証 / retryを実装する

- ラベル: P1
- 分類: 基盤・ツール（外部モデルを Model Registry へ取得する download core のため）
- 目的（本文より）: 「Model Registryへ外部モデルを取得するdownload coreを実装する。」
- 完了条件（本文より）:
  - download
  - hash verify
  - retry
  - atomic install
  - tests
- 設計書: [MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)
- 実装場所: tools/model_registry/src/model_registry.cpp（manifest の source_kind 検査のみ確認。download 処理は未確認）
- 実装漏れチェック:
  - [ ] download（確認できず / テスト: なし）
  - [ ] hash verify（確認できず / テスト: なし）
  - [ ] retry（確認できず / テスト: なし）
  - [ ] atomic install（確認できず / テスト: なし）
  - [ ] tests（本 Issue 用のテストは確認できず / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/40

### #39 Training Checkpoint: periodic/latest/best 管理を実装する

- ラベル: P1
- 分類: 基盤・ツール（checkpoint の latest・定期保存・best の管理のため）
- 目的（本文より）: 「checkpoint core上にlatest・定期保存・bestの管理を追加する。」
- 完了条件（本文より）:
  - latest
  - periodic
  - best pointer
  - retention tests
- 設計書: [CHECKPOINT_MANAGER_V1](../training/CHECKPOINT_MANAGER_V1.md)、[TRAINING_CHECKPOINT_V1](../training/TRAINING_CHECKPOINT_V1.md)
- 実装場所: tools/checkpoint_manager/include/kadoka/training/checkpoint_manager.hpp、tools/checkpoint_manager/src/checkpoint_manager.cpp（latest_checkpoint、latest・best の prefix）、tests/checkpoint_manager_test.cpp
- 実装漏れチェック:
  - [x] latest（latest_checkpoint / テスト: あり）
  - [ ] periodic（定期保存の処理は確認できず / テスト: なし）
  - [x] best pointer（best の prefix / テスト: あり）
  - [ ] retention tests（確認できず / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/39

### #38 Multi-engine Relabeling: バッチ実行と計算予算制御を実装する

- ラベル: P0
- 分類: 基盤・ツール（複数 sample の再評価を batch で実行し、計算資源の上限で止めるため）
- 目的（本文より）: 「複数sampleの再評価をbatch実行し、上限計算資源内で停止できるようにする。」
- 完了条件（本文より）:
  - batch queue
  - budget stop
  - partial result persistence
  - tests
- 設計書: [RELABEL_BATCH_V1](../ai/RELABEL_BATCH_V1.md)、[MULTI_ENGINE_RELABELING_V1](../ai/MULTI_ENGINE_RELABELING_V1.md)
- 実装場所: tools/relabeler/include/kadoka/relabel/batch.hpp、tools/relabeler/src/batch.cpp（RelabelBatchQueue、RelabelBatchStop）、tools/relabeler/include/kadoka/relabel/batch_file_store.hpp、tools/relabeler/src/batch_file_store.cpp（RelabelBatchFileStore）、tests/kadoka_relabel_batch_test.cpp
- 実装漏れチェック:
  - [x] batch queue（RelabelBatchQueue / テスト: あり）
  - [x] budget stop（RelabelBatchStop / テスト: あり）
  - [x] partial result persistence（RelabelBatchFileStore / テスト: あり）
  - [x] tests（tests/kadoka_relabel_batch_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/38

### #36 AIリーグ: Match Result Store とGameRecord出力を実装する

- ラベル: P1
- 分類: 基盤・ツール（対局結果を保存し、共通 GameRecord へ接続する基盤のため）
- 目的（本文より）: 「対局結果を保存し、共通GameRecordへ接続する。」
- 完了条件（本文より）:
  - result store
  - GameRecord link
  - tests
- 設計書: [LEAGUE_RATING_STORE_V1](../ai/LEAGUE_RATING_STORE_V1.md)、[LEAGUE_MATCH_SCHEDULER_V1](../ai/LEAGUE_MATCH_SCHEDULER_V1.md)、[GAME_HISTORY_RECORD](../specifications/GAME_HISTORY_RECORD.md)
- 実装場所: tools/ai_league/include/kadoka/league/match_scheduler.hpp（match_id）、tools/ai_league/include/kadoka/league/rating_store.hpp（GameResult、record_result）。Match Result Store と GameRecord 接続は未確認。
- 実装漏れチェック:
  - [ ] result store（対局結果を保存する Match Result Store は確認できず。RatingStore は別責務 / テスト: 本 Issue 用なし）
  - [ ] GameRecord link（確認できず / テスト: なし）
  - [ ] tests（本 Issue 用のテストは確認できず。tests/kadoka_rating_store_test.cpp は別責務 / テスト: 本 Issue 用なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/36

### #24 AI Package Security Checker: manifest要求権限とPolicyの判定を実装する

- ラベル: P1
- 分類: 基盤・ツール（AI Package の要求権限とユーザーの Security Policy を照合するため）
- 目的（本文より）: 「Model Hub / AI Package Manager側で、AI Packageの要求権限とユーザーSecurity Policyを照合するSecurity Checkerを実装する。」
- 完了条件（本文より）:
  - Policy model
  - checker
  - reason codes
  - tests
  - doc/security
- 設計書: [MODEL_HUB_SECURITY_PROFILE](../specifications/MODEL_HUB_SECURITY_PROFILE.md)、[AI_PACKAGE_MANIFEST_PERMISSIONS](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)、[MODEL_HUB_TRUST_STORE](../specifications/MODEL_HUB_TRUST_STORE.md)
- 実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp（SecurityProfile、UserSecurityProfile）、tools/model_registry/src/model_hub_security_profile.cpp、ai_package/src/sandbox_policy.cpp、ai_package/src/manifest_permissions.cpp
- 実装漏れチェック:
  - [x] Policy model（SecurityProfile / テスト: あり）
  - [x] checker（sandbox_policy.cpp、manifest_permissions.cpp / テスト: あり）
  - [x] reason codes（DenialCode、Denial / テスト: あり）
  - [x] tests（tests/model_hub_security_profile_test.cpp、tests/ai_package_manifest_permissions_test.cpp）
  - [x] doc/security（doc/security/ は存在せず、doc/specifications/MODEL_HUB_SECURITY_PROFILE.md に配置 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/24

### #22 兄弟プロジェクト共通メタデータ項目を定義し文書化する

- ラベル: P2
- 分類: 基盤・ツール（将棋・オセロ・テトリスの AI package と model のメタデータ項目を揃えるため）
- 目的（本文より）: 「Shougi / Othello / TetrisのAI package/model metadataで共通利用する項目を将棋側に定義し、兄弟プロジェクトへ移植可能な契約として文書化する。」
- 完了条件（本文より）:
  - metadata common schema draft
  - game-specific extension point
  - provenance/license field
  - docに兄弟repoとの対応表
  - 将棋既存manifestとの整合確認
- 設計書: [AI_MODEL_METADATA](../specifications/AI_MODEL_METADATA.md)、[SIBLING_PROJECT_ALIGNMENT](../architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 実装場所: doc/specifications/AI_MODEL_METADATA.md（文書）、models/examples/family_metadata.json（license と game の例）、tools/family_metadata/script/validate_metadata.py
- 実装漏れチェック:
  - [x] metadata common schema draft（doc/specifications/AI_MODEL_METADATA.md / テスト: なし）
  - [ ] game-specific extension point（確認できず / テスト: なし）
  - [x] provenance/license field（models/examples/family_metadata.json の license / テスト: なし）
  - [ ] 兄弟repoとの対応表（doc/architecture/SIBLING_PROJECT_ALIGNMENT.md に対応表は確認できず / テスト: なし）
  - [ ] 将棋既存manifestとの整合確認（確認できず / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/22

### #16 賢者メリースライム: コンポーネント統合I/Fと決定論モードを実装する

- ラベル: P0
- 分類: 強さ＋別の目的（強さに関わる Engine 統合が目的。別の目的は本文の「決定論モード」と再現性の要求）
- 目的（本文より）: 「賢者メリースライムが評価関数・ML・定跡・探索等を交換可能な部品として統合できる最小Engine骨格を実装する。」
- 完了条件（本文より）:
  - engine skeleton
  - component aggregation
  - deterministic mode
  - tests
  - doc/ai
- 設計書: [SAGE_COMPOSITION_V1](../specifications/SAGE_COMPOSITION_V1.md)、[SAGE_STRENGTH_TARGET](../specifications/SAGE_STRENGTH_TARGET.md)、[ALPHA_BETA_SEARCH_V1](../ai/tree/ALPHA_BETA_SEARCH_V1.md)（文書は doc/specifications 配下にあり、doc/ai 直下ではない）
- 実装場所: engine/include/kadoka/engine.hpp（汎用 Engine）、tools/alpha_beta/src/alpha_beta_search.cpp、tools/move_selector/src/move_selector.cpp（seed と randomizer）、tools/score_fusion/src/score_fusion.cpp。賢者専用の MerrySlimeEngine は確認できず。
- 実装漏れチェック:
  - [ ] engine skeleton（MerrySlimeEngine は確認できず / テスト: なし）
  - [ ] component aggregation（賢者としての統合は確認できず。ScoreFusion は別部品 / テスト: 賢者用なし）
  - [x] deterministic mode（MoveSelector の seed と randomizer / テスト: あり）
  - [x] tests（tests/alpha_beta_search_test.cpp、tests/move_selector_test.cpp）
  - [x] doc/ai（SAGE_COMPOSITION_V1 が doc/specifications に存在 / テスト: なし）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16

### #15 かたいやつ: Badness / Risk evaluator 共通I/Fを実装する

- ラベル: P1
- 分類: 強さ＋別の目的（危険手除外が主で、勝ち切り・Elo を含む。#428 の分類に合わせて補正）
- 目的（本文より）: 「合法手ごとの Badness / Risk / Collapse を返す交換可能な評価I/Fを実装する。」
- 完了条件（本文より）:
  - BadMoveEvaluator 共通I/F
  - BadMoveScore の値域・意味・validation
  - reference RuleBasedBadMoveEvaluator
  - safety / least-bad selection helper
  - all moves unsafe 時に least-bad を返す
  - Risk Search との接続境界の文書化
  - Mistake Collector / Blame Assignment との学習フローの文書化
  - deterministic behavior
  - unit tests
  - CMake / CTest 登録
  - doc/ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md の追加
- 設計書: 未作成（doc/ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md は存在しない。関連: [RISK_SEARCH_STRATEGY_V1](../training/RISK_SEARCH_STRATEGY_V1.md)、[MISTAKE_COLLECTOR_V1](../training/MISTAKE_COLLECTOR_V1.md)、[BLAME_ASSIGNMENT_V1](../training/BLAME_ASSIGNMENT_V1.md)、[MOVE_SELECTOR_V1](../training/MOVE_SELECTOR_V1.md)）
- 実装場所: 未実装（コード参照なし。BadMoveEvaluator、BadMoveScore、RuleBasedBadMoveEvaluator は確認できず。既存の周辺部品は RiskSearchStrategy、MoveSelector、MistakeCollector、BlameAssignment）
- 実装漏れチェック:
  - [ ] BadMoveEvaluator 共通I/F（実装場所なし / テスト: なし）
  - [ ] BadMoveScore の値域・意味・validation（実装場所なし / テスト: なし）
  - [ ] reference RuleBasedBadMoveEvaluator（実装場所なし / テスト: なし）
  - [ ] safety / least-bad selection helper（実装場所なし / テスト: なし）
  - [ ] all moves unsafe 時に least-bad を返す（実装場所なし / テスト: なし）
  - [ ] Risk Search との接続境界の文書化（文書なし / テスト: なし）
  - [ ] Mistake Collector / Blame Assignment との学習フローの文書化（文書なし / テスト: なし）
  - [ ] deterministic behavior（実装場所なし / テスト: なし）
  - [ ] unit tests（実装場所なし / テスト: なし）
  - [ ] CMake / CTest 登録（確認できず / テスト: なし）
  - [ ] doc/ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md（未作成）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/15

### #14 公式モデル: Training Recipe / source weight manifest を定義する

- ラベル: P1
- 分類: 基盤・ツール（公式モデルが使った Dataset Recipe と source weight を再現可能な manifest として保存するため）
- 目的（本文より）: 「Kadoka公式モデルとAI作成ツールの自由設定を分離するため、公式モデルが使用したDataset Recipeとsource weightを再現可能なmanifestとして保存する。」
- 完了条件（本文より）:
  - recipe schema
  - validation
  - serialization
  - tests
  - doc/training
- 設計書: [TRAINING_RECIPE_V1](../training/TRAINING_RECIPE_V1.md)
- 実装場所: tools/training_recipe/include/kadoka/training/training_recipe.hpp、tools/training_recipe/src/training_recipe.cpp（OfficialTrainingRecipe、TrainingSourceWeights）、tests/training_recipe_test.cpp
- 実装漏れチェック:
  - [x] recipe schema（OfficialTrainingRecipe / テスト: あり）
  - [x] validation（tools/training_recipe/src/training_recipe.cpp / テスト: あり）
  - [x] serialization（tools/training_recipe/src/training_recipe.cpp / テスト: あり）
  - [x] tests（tests/training_recipe_test.cpp）
  - [x] doc/training（doc/training/TRAINING_RECIPE_V1.md）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/14

### #11 AI作成ツール: Parser共通I/Fと中間Record形式を実装する

- ラベル: P1
- 分類: 基盤・ツール（JSON・TXT・CSV・棋譜等を共通中間表現へ変換する Parser 境界のため）
- 目的（本文より）: 「AI作成ツールがJSON/TXT/CSV/棋譜等を共通中間表現へ変換できるParser境界を実装する。」
- 完了条件（本文より）:
  - Parser I/F
  - 共通中間表現
  - Core JSONL parser
  - 追加 reference parser
  - tests
  - doc
- 設計書: [TRAINING_PARSER_V1](../training/TRAINING_PARSER_V1.md)
- 実装場所: tools/training_parser/include/kadoka/training/parser.hpp（Parser、ParsedRecord、ParserRegistry）、tools/training_parser/include/kadoka/training/core_history_parser.hpp（CoreHistoryParser）、tools/training_parser/include/kadoka/training/sfen_lines_parser.hpp（SfenLinesParser）、tests/training_parser_test.cpp
- 実装漏れチェック:
  - [x] Parser I/F（Parser、ParserRegistry / テスト: あり）
  - [x] 共通中間表現（ParsedRecord / テスト: あり）
  - [x] Core JSONL parser（CoreHistoryParser / テスト: あり）
  - [x] 追加 reference parser（SfenLinesParser / テスト: あり）
  - [x] tests（tests/training_parser_test.cpp）
  - [x] doc（doc/training/TRAINING_PARSER_V1.md）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/11

### #10 Model Registry: model manifest v1 とローカル登録APIを実装する

- ラベル: P1
- 分類: 基盤・ツール（同一形式でモデルを識別・登録する Model Registry のため）
- 目的（本文より）: 「bundled / downloaded / user-trained modelを同一形式で識別・登録するModel Registryの最小実装を作る。」
- 完了条件（本文より）:
  - manifest v1
  - local registry API
  - compatibility check
  - tests
  - doc/model_hub
- 設計書: [MODEL_REGISTRY_V1](../model_hub/MODEL_REGISTRY_V1.md)
- 実装場所: tools/model_registry/include/kadoka/model_registry/model_registry.hpp（ModelManifest、LocalModelRegistry、CompatibilityResult）、tools/model_registry/src/model_registry.cpp、tests/kadoka_model_registry_test.cpp
- 実装漏れチェック:
  - [x] manifest v1（ModelManifest / テスト: あり）
  - [x] local registry API（LocalModelRegistry / テスト: あり）
  - [x] compatibility check（CompatibilityResult / テスト: あり）
  - [x] tests（tests/kadoka_model_registry_test.cpp）
  - [x] doc/model_hub（doc/model_hub/MODEL_REGISTRY_V1.md）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/10

### #9 Training Checkpoint: 学習状態の save/load/resume を実装する

- ラベル: P0
- 分類: 基盤・ツール（長時間学習を同一状態から再開するための checkpoint core のため）
- 目的（本文より）: 「長時間学習を停止し、optimizer等を含む同一状態から再開できるcheckpoint coreを実装する。」
- 完了条件（本文より）:
  - save/load
  - resume continuity tests
  - corruption detection
  - doc
- 設計書: [TRAINING_CHECKPOINT_V1](../training/TRAINING_CHECKPOINT_V1.md)、[CHECKPOINT_MANAGER_V1](../training/CHECKPOINT_MANAGER_V1.md)
- 実装場所: tools/checkpoint_store/include/kadoka/training/checkpoint_store.hpp、tools/checkpoint_store/src/checkpoint_store.cpp（CheckpointState、FNV-1a による破損検出）、tests/checkpoint_store_test.cpp
- 実装漏れチェック:
  - [x] save/load（tools/checkpoint_store/src/checkpoint_store.cpp / テスト: あり）
  - [x] resume continuity tests（tests/checkpoint_store_test.cpp の optimizer・rng・dataset_cursor の一致検査 / テスト: あり）
  - [x] corruption detection（checkpoint_store.cpp の FNV-1a と拒否検査 / テスト: あり）
  - [x] doc（doc/training/TRAINING_CHECKPOINT_V1.md）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/9

### #8 Multi-engine Relabeling: 1局面を複数AIへ再評価して結果を追記する

- ラベル: P0
- 分類: 基盤・ツール（1 局面を複数 AI で再評価し、結果を追記する Relabel 処理のため）
- 目的（本文より）: 「1つの既存局面を複数AIへ評価依頼し、元データを上書きせず再評価結果として追記する最小Relabel処理を実装する。」
- 完了条件（本文より）:
  - relabel API
  - 2つ以上のAIで再評価可能
  - provenance 保存
  - tests
- 設計書: [MULTI_ENGINE_RELABELING_V1](../ai/MULTI_ENGINE_RELABELING_V1.md)
- 実装場所: tools/relabeler/include/kadoka/relabel/relabeler.hpp（Relabeler、RelabelEvaluator、RelabelRecord）、tools/relabeler/src/relabeler.cpp（provenance）、tests/kadoka_relabeler_test.cpp
- 実装漏れチェック:
  - [x] relabel API（Relabeler、RelabelEvaluator / テスト: あり）
  - [ ] 2つ以上のAIで再評価可能（2 件以上の評価器での再評価テストは確認できず / テスト: 確認できず）
  - [x] provenance 保存（tools/relabeler/src/relabeler.cpp / テスト: あり）
  - [x] tests（tests/kadoka_relabeler_test.cpp）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/8

### #6 共通学習データ: BoardState/GameAux参照型 TrainingRecord schema v1を実装する

- ラベル: P0
- 分類: 基盤・ツール（対局原本を参照する共通の学習レコード schema のため）
- 目的（本文より）: 「Game Coreが出力するBoardState JSONL / GameAux JSONLを原本として、self-play / league / external gameを学習・評価へ接続する共通TrainingRecord schema v1を実装する。」
- 完了条件（本文より）:
  - schema v1
  - encode/decode API
  - #85 join
  - tests
  - doc/specifications
- 設計書: [TRAINING_SAMPLE_V1](../training/TRAINING_SAMPLE_V1.md)、[GAME_HISTORY_RECORD](../specifications/GAME_HISTORY_RECORD.md)（doc/specifications 配下の本 Issue 専用文書は確認できず）
- 実装場所: tools/training_sample/include/kadoka/training_sample/training_sample.hpp、tools/training_sample/src/training_sample.cpp（TrainingSample、schema_version）、tests/training_sample_test.cpp
- 実装漏れチェック:
  - [x] schema v1（TrainingSample、schema_version / テスト: あり）
  - [x] encode/decode API（round-trip テスト経由で確認 / テスト: あり）
  - [ ] #85 join（game_id + ply の join は確認できず。#85 の文書・コードも確認できず / テスト: なし）
  - [x] tests（tests/training_sample_test.cpp）
  - [ ] doc/specifications（本 Issue 専用の文書は doc/training/TRAINING_SAMPLE_V1.md に配置されており、doc/specifications 配下には確認できず）
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/6
