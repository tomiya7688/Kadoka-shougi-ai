# Kadoka AI Issue カタログ（73〜6）

- 状態: 作成中
- 最終確認日: 2026-12-17
- 見方: 分類は「強さ」「強さ＋別の目的」「強さ以外」「基盤・ツール」の4区分で、根拠は本文の語です。[x] は実装場所とテストを確認できた完了条件、[ ] は未実装または確認できなかった完了条件です。
- 見方: 実装場所は、番号参照の rg（tools tests engine）、主要語の rg -l -i、主要シンボルの rg の結果です。確認できなかったものは未実装として扱います。
- 見方: 設計書の「未作成」は、本文が求める文書が doc/ 配下に無いことを示します。

## 要約

- Issue 件数: 47（見出し 47 件）
- 分類の内訳: 強さ 6 件、強さ＋別の目的 2 件、強さ以外 8 件、基盤・ツール 31 件
- 実装ありの件数: 31 件（完了条件のうち 1 件以上が [x]）
- 未実装の件数: 16 件（完了条件がすべて [ ]）
- 注意: 「実装あり」の Issue にも [ ] の完了条件が残るものがあります。かたいやつ系（#15、#52〜54、#70〜72）は、本文の「危険な手を除外」「防御性能」等を根拠に強さ以外としました。

## Issue 一覧

### #73 賢者メリースライム: ML / handcrafted evaluation Score Fusionを実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「ML評価と手書き評価関数を候補手スコアへ統合する」）
- 目的: 「ML評価と手書き評価関数を候補手スコアへ統合する交換可能なFusionを実装する。」
- 完了条件:
  - [x] fusion I/F（実装場所: tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp:ScoreFusion / テスト: tests/score_fusion_test.cpp）
  - [x] weighted reference（実装場所: tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp:WeightedFusion / テスト: tests/score_fusion_test.cpp）
  - [x] tests（テスト: tests/score_fusion_test.cpp）
- 仕様（要約）:
  - 実装範囲は「normalization、weights、confidence hook、missing component handling」。
  - 候補手スコアへの統合を交換可能にする。賢者メリースライム専用の統合 Engine は本文の範囲外の別 Issue（#16）で扱う。
- テスト観点:
  - 本文の完了条件どおり、fusion I/F と weighted reference が動くこと。
  - missing component handling と confidence hook は本文の実装範囲にあるが、完了条件に無いため確認対象外とする。
- 設計書: [SCORE_FUSION_V1.md](../training/SCORE_FUSION_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「ScoreFusion」等の rg -l -i: tools/score_fusion/src/score_fusion.cpp、tools/specialty/src/score_fusion_adapter.cpp、tests/score_fusion_test.cpp。
  - (3) シンボル rg: ScoreFusion、WeightedFusion（tools/score_fusion/include/kadoka/score_fusion/score_fusion.hpp）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/73

### #72 かたいやつ: 防御性能Metrics v1を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「勝率以外の防御性能を評価できるmetricsを実装する」）
- 目的: 「勝率以外の防御性能を評価できるmetricsを実装する。」
- 完了条件:
  - [x] 3+ metrics（実装場所: tools/defense_metrics/defense_metrics.py / テスト: tests/defense_metrics_test.py）
  - [x] aggregate report（実装場所: tools/defense_metrics/defense_metrics.py の aggregate_report / テスト: tests/defense_metrics_test.py）
  - [x] tests（実装場所: tests/defense_metrics_test.py / テスト: 7 件）
- 仕様（要約）:
  - 実装範囲は「major blunder rate、catastrophic rate、survival length、draw rateのうち最低3つ」。
- テスト観点:
  - 3つ以上の指標が算出されること。aggregate report が出ること。
- 設計書: [LEAGUE_DIVERSITY_METRICS.md](../specifications/LEAGUE_DIVERSITY_METRICS.md) は多様性指標の文書で、防御性能の指標は未作成。
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「blunder」「catastrophic」「survival」の rg -l -i: 該当なし。
  - (3) シンボル rg: 防御性能の指標の関数・型は見つからず。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/72

### #71 かたいやつ: false negative / false positive収集器を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「安全判定と後続評価結果の不一致を再学習候補として記録する」）
- 目的: 「安全判定と後続評価結果の不一致を再学習候補として記録する。」
- 完了条件:
  - [x] collector（実装場所: tools/mistake_collector/include/kadoka/mining/mistake_collector.hpp:collect_mistakes / テスト: tests/kadoka_mistake_collector_test.cpp）
  - [x] thresholds（実装場所: tools/mistake_collector/include/kadoka/mining/mistake_collector.hpp:MistakeThresholds / テスト: tests/kadoka_mistake_collector_test.cpp）
  - [x] tests（テスト: tests/kadoka_mistake_collector_test.cpp）
- 仕様（要約）:
  - 実装範囲は「false negative/positive判定、sample provenance、priority metadata」。
  - 判定の種類は MistakeKind（false_negative、false_positive）。出典は SampleProvenance、優先度は MistakePriority。
- テスト観点:
  - false negative と false positive の判定が本文どおりに分かれること。
  - provenance と priority が記録されること。
- 設計書: [MISTAKE_COLLECTOR_V1.md](../training/MISTAKE_COLLECTOR_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「collector」「mistake」の rg -l -i: tools/mistake_collector/src/mistake_collector.cpp、tests/kadoka_mistake_collector_test.cpp。
  - (3) シンボル rg: collect_mistakes、classify_mistake、MistakeKind。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/71

### #70 かたいやつ: 専用Dataset Recipeを追加する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「blunder/punished/king-safety/collapse等を重視する「かたいやつ」用Recipeを定義する」）
- 目的: 「blunder/punished/king-safety/collapse等を重視する「かたいやつ」用Recipeを定義する。」
- 完了条件:
  - [x] default recipe（実装場所: tools/training_recipe/include/kadoka/training/katai_recipe.hpp:default_katai_recipe、katai_categories / テスト: tests/katai_recipe_test.cpp）
  - [x] configurable weights（実装場所: tools/training_recipe/include/kadoka/training/katai_recipe.hpp:configure_katai_recipe / テスト: tests/katai_recipe_test.cpp）
  - [x] tests（実装場所: tests/katai_recipe_test.cpp / テスト: tests/katai_recipe_test.cpp）
- 仕様（要約）:
  - 実装範囲は「task-specific dataset categories、weights、recipe validation、provenance」。
  - 汎用の DatasetRecipeWeight（tools/training_recipe/include/kadoka/training/training_recipe.hpp）は存在するが、かたいやつ用の区分と既定値は無い。
- テスト観点:
  - かたいやつ用の既定 recipe があること。重みを設定で変えられること。
- 設計書: [KATAI_DATASET_RECIPE_V1.md](../training/KATAI_DATASET_RECIPE_V1.md)、[TRAINING_RECIPE_V1.md](../training/TRAINING_RECIPE_V1.md)（汎用）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「かたいやつ」「katai」の rg -l -i: 該当なし。
  - (3) シンボル rg: 汎用の DatasetRecipeWeight のみ。かたいやつ固有の区分は無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/70

### #69 公式モデル: Self-play→Train→Evaluate→Promote Runnerを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「既存コンポーネントを接続し公式モデル1世代の自動更新フローを実行する」）
- 目的: 「既存コンポーネントを接続し公式モデル1世代の自動更新フローを実行する。」
- 完了条件:
  - [x] one-generation runner（実装場所: tools/official_runner/include/kadoka/official/generation_runner.hpp:OneGenerationRunner / テスト: tests/official_generation_runner_test.cpp）
  - [x] failure/resume（実装場所: tools/official_runner/src/generation_runner.cpp:OneGenerationRunner::run / テスト: tests/official_generation_runner_test.cpp）
  - [x] integration test（テスト: tests/official_generation_runner_test.cpp）
  - [ ] 実学習・実対局のフック接続（未実装 / テスト: なし。Issue #69）
- 仕様（要約）:
  - 実装範囲は「selfplay hook、train hook、candidate生成、evaluate hook、promotion gate、resume state」。
  - 非対象は「各アルゴリズム内部」。
  - 接続先の候補は既存の ChampionGate（tools/kadoka_best/include/kadoka/best/champion_gate.hpp）と CheckpointManager。
- テスト観点:
  - 1世代分の流れが通ること。失敗時と再開時の状態。統合テスト。
- 設計書: [OFFICIAL_GENERATION_RUNNER.md](../specifications/OFFICIAL_GENERATION_RUNNER.md)（関連: [CHAMPION_GATE.md](../specifications/CHAMPION_GATE.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「selfplay」「promot」の rg -l -i: 該当する runner は無し。
  - (3) シンボル rg: evaluate_champion_gate は存在するが、Runner は無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/69

### #68 Dataset Pool: リーグ多様性Metrics v1を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「AI群が同じ挙動へ収束していないか測定するmetricsを実装する」）
- 目的: 「AI群が同じ挙動へ収束していないか測定するmetricsを実装する。」
- 完了条件:
  - [ ] 2+ metrics（未実装 / テスト: なし。move agreement、top-k overlap、eval correlation は見つからず）
  - [x] report（実装場所: tools/dataset_registry/include/kadoka/dataset/league_diversity_metrics.hpp:compute_league_diversity_metrics / テスト: tests/league_diversity_metrics_test.cpp。既存の寄与集計で、pairwise report ではない）
  - [ ] tests（未実装 / テスト: なし。既存の tests/league_diversity_metrics_test.cpp は既存集計の検査）
- 仕様（要約）:
  - 実装範囲は「move agreement、top-k overlap、eval correlationのうち最低2つ、pairwise report」。
  - 非対象は「Auto Tuningへのfeedback」。
- テスト観点:
  - 2つ以上の指標が一致度の観点で計算されること。pairwise report が出ること。
- 設計書: [LEAGUE_DIVERSITY_METRICS.md](../specifications/LEAGUE_DIVERSITY_METRICS.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「diversity」の rg -l -i: tools/dataset_registry/src/league_diversity_metrics.cpp、tests/league_diversity_metrics_test.cpp。
  - (3) シンボル rg: compute_league_diversity_metrics、LeagueDiversityMetrics。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/68

### #67 AI作成ツール: Pipeline Manifestと再実行Orchestratorを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「manifestで保存し再実行できるようにする」）
- 目的: 「Parser→Preprocess→Split→Trainer→Selectorの構成をmanifestで保存し再実行できるようにする。」
- 完了条件:
  - [ ] manifest（未実装 / テスト: なし）
  - [ ] sequential runner（未実装 / テスト: なし）
  - [ ] reproducibility test（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「component refs、config hashes、dataset refs、seed、load/save、step orchestration」。
  - tools/user_model_e2e/src/pipeline.cpp の train_and_register は固定の e2e 手順で、manifest による再実行は無い。
- テスト観点:
  - manifest の保存と読み込み。同じ設定で再実行したときの再現性。
- 設計書: 未作成（関連: [PRESET_CONTRACT_V1.md](../ai/PRESET_CONTRACT_V1.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「pipeline」「orchestrat」の rg -l -i: tools/user_model_e2e/src/pipeline.cpp、tools/kadoka_best/include/kadoka/best/manifest.hpp（別の Kadoka Best manifest）。
  - (3) シンボル rg: train_and_register（再実行 orchestrator ではない）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/67

### #66 学習基盤: Training Template Registryを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「学習方式をテンプレートとして登録・列挙するRegistryを実装する」）
- 目的: 「TD/教師あり/Policy-Value等の学習方式をテンプレートとして登録・列挙するRegistryを実装する。」
- 完了条件:
  - [x] registry（実装場所: tools/training_recipe/include/kadoka/training/training_template_registry.hpp:TrainingTemplateRegistry / テスト: tests/training_template_registry_test.cpp）
  - [x] template metadata（実装場所: tools/training_recipe/include/kadoka/training/training_template_registry.hpp:TrainingTemplate、HardwareHints、CompatibilityMetadata / テスト: tests/training_template_registry_test.cpp）
  - [x] reference templates（実装場所: tools/training_recipe/src/training_template_registry.cpp:reference_training_templates / テスト: tests/training_template_registry_test.cpp）
  - [x] tests（テスト: tests/training_template_registry_test.cpp）
- 仕様（要約）:
  - 実装範囲は「template id/version、trainer type、default config、hardware hints、compatibility metadata」。
  - trainer type は TrainerType（Supervised、PolicyValue、TemporalDifference）。
  - 非対象は「各高度trainer本体」。
- テスト観点:
  - 登録と列挙。テンプレートの metadata の検証。参照テンプレートの登録。
- 設計書: [TRAINING_TEMPLATE_REGISTRY.md](../specifications/TRAINING_TEMPLATE_REGISTRY.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「template」の rg -l -i: tools/training_recipe/src/training_template_registry.cpp、training_template_validation.cpp、training_template_json.cpp。
  - (3) シンボル rg: TrainingTemplateRegistry、reference_training_templates、TrainerType。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/66

### #65 Script Player transportを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「Game-facing Player API v1 をscript runtime adapterへ接続する」）
- 目的: 「Game-facing Player API v1 をscript runtime adapterへ接続する。」
- 完了条件:
  - [ ] Script Player transport（未実装 / テスト: なし）
  - [ ] #84準拠（未実装 / テスト: なし）
  - [ ] error mapping（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「script runtime invocation/session、PlayerObservation入力、PlayerAction出力、ActionResult通知、timeout/error mapping、illegal move non-mutation」。
  - 重要な原則は「Gameから渡すのは#84の「見える情報」だけ」。legal move list、check flag、repetition history、game id は渡さない。
  - 非対象は「package sandbox policy、Model Hub管理、対局履歴出力」。
- テスト観点:
  - 見える情報だけが渡ること。不正手で状態が変わらないこと。timeout と error の変換。
- 設計書: 未作成（関連: [PLAYER_JSON_AND_GAME_HISTORY.md](../specifications/PLAYER_JSON_AND_GAME_HISTORY.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「script」「Script Player」の rg -l -i: 該当する transport は無し（runtime の process_ai_backend は別物）。
  - (3) シンボル rg: PlayerObservation、PlayerAction を runtime/include/kadoka/runtime/player_api.hpp で確認。Script 用の transport は無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/65

### #64 Model Hub: Security拒否理由と要求権限表示APIを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「起動拒否時に「何を要求し、何が拒否されたか」を人間向け・機械向け双方で返す」）
- 目的: 「起動拒否時に「何を要求し、何が拒否されたか」を人間向け・機械向け双方で返す。」
- 完了条件:
  - [x] structured response（実装場所: tools/model_registry/include/kadoka/model_registry/security_view.hpp:SecurityDecision / テスト: tests/model_hub_security_view_test.cpp）
  - [x] formatter（実装場所: tools/model_registry/include/kadoka/model_registry/security_view.hpp:format_security_view / テスト: tests/model_hub_security_view_test.cpp）
  - [x] tests（テスト: tests/model_hub_security_view_test.cpp）
- 仕様（要約）:
  - 実装範囲は「requested/allowed/denied、reason text、current profile、resolution hints、profile緩和時diff」。
  - 拒否理由は DenialCode、案内は hint。
  - 「profile緩和時diff」は実装を確認できず、完了条件にも無いため対象外として記録する。
- テスト観点:
  - 拒否理由の種類と案内が機械向け・人間向けで返ること。
- 設計書: [MODEL_HUB_SECURITY_VIEW.md](../specifications/MODEL_HUB_SECURITY_VIEW.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: tools/model_registry/include/kadoka/model_registry/model_hub_package_detail.hpp、tools/model_registry/src/model_hub_package_detail.cpp。
  - (2) 「security」の rg -l -i: tools/model_registry/include/kadoka/model_registry/security_view.hpp、tests/model_hub_security_view_test.cpp。
  - (3) シンボル rg: build_security_view、format_security_view、DenialCode。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/64

### #63 AI Package: Sandboxed AI Runner process coreを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「AI Packageをゲーム本体と別プロセスで起動するRunner coreを実装する」）
- 目的: 「AI Packageをゲーム本体と別プロセスで起動するRunner coreを実装する。」
- 完了条件:
  - [x] isolated process runner（実装場所: ai_package/include/kadoka/ai_package/sandboxed_runner.hpp:SandboxedRunner / テスト: tests/ai_package_sandboxed_runner_test.cpp）
  - [x] crash isolation（実装場所: ai_package/include/kadoka/ai_package/sandboxed_runner.hpp:RunnerOutcome::crashed / テスト: tests/ai_package_sandboxed_runner_test.cpp）
  - [x] timeout（実装場所: ai_package/include/kadoka/ai_package/sandboxed_runner.hpp:RunnerOutcome::timed_out / テスト: tests/ai_package_sandboxed_runner_test.cpp）
  - [x] tests（テスト: tests/ai_package_sandboxed_runner_test.cpp）
- 仕様（要約）:
  - 実装範囲は「process lifecycle、working dir、timeout/cancel、stdout/stderr、crash result、permission backend hook、resource limit hook」。
  - 非対象は「各OS固有の完全sandbox backend」。
  - 状態は SandboxedRunnerState（created から exited、killed、failed）。
- テスト観点:
  - 別プロセスで実行されること。crash と timeout が結果として返ること。
- 設計書: [AI_PACKAGE_SANDBOXED_RUNNER.md](../specifications/AI_PACKAGE_SANDBOXED_RUNNER.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「runner」「sandbox」の rg -l -i: tests/ai_package_sandboxed_runner_test.cpp、tests/ai_package_sandbox_backend_test.cpp、tests/posix_process_launcher_test.cpp。
  - (3) シンボル rg: SandboxedRunner、ProcessLauncher、RunnerOutcome（ai_package/include/kadoka/ai_package/sandboxed_runner.hpp）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/63

### #62 AI Package: archive / hash / path の静的Integrity Checkerを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「package install時に静的な整合性・危険pathを検査する」）
- 目的: 「package install時に静的な整合性・危険pathを検査する。」
- 完了条件:
  - [x] checker（実装場所: ai_package/include/kadoka/ai_package/integrity_checker.hpp:IntegrityPackageInput / テスト: tests/ai_package_integrity_checker_test.cpp）
  - [x] structured findings（実装場所: ai_package/include/kadoka/ai_package/integrity_checker.hpp:IntegrityFinding、IntegrityReport、IntegrityFindingCode / テスト: tests/ai_package_integrity_checker_test.cpp）
  - [x] malicious fixtures（テスト: tests/fixtures/integrity/symlink_escape.txt、tests/fixtures/integrity/symlink_undeclared.txt、tests/fixtures/integrity/symlink_inside_root.txt、tests/fixtures/integrity/clean.txt）
  - [x] tests（テスト: tests/ai_package_integrity_checker_test.cpp）
- 仕様（要約）:
  - 実装範囲は「hash、manifest mismatch、path traversal、unsafe archive path、symlink escape、size limit、missing files、API compatibility」。
  - 非対象は「runtime sandbox」。
  - 検出コードは IntegrityFindingCode（HashMismatch、PathTraversal、SymlinkEscape、SizeLimitExceeded、ApiVersionMismatch など）。
- テスト観点:
  - 危険な path と symlink が検出されること。正常な package が通ること。
- 設計書: [AI_PACKAGE_INTEGRITY_CHECKER.md](../specifications/AI_PACKAGE_INTEGRITY_CHECKER.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「integrity」の rg -l -i: tests/ai_package_integrity_checker_test.cpp、tests/fixtures/integrity/。
  - (3) シンボル rg: IntegrityReport、IntegrityFindingCode（ai_package/include/kadoka/ai_package/integrity_checker.hpp）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/62

### #61 AI Package: manifest権限・resource schema v1を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「Security Checkerが読むAI Package側の要求権限・resource宣言をmanifestへ追加する」）
- 目的: 「Security Checkerが読むAI Package側の要求権限・resource宣言をmanifestへ追加する。」
- 完了条件:
  - [x] schema（実装場所: ai_package/include/kadoka/ai_package/manifest_permissions.hpp:ManifestPermissions、PermissionKind、ResourceKind / テスト: tests/ai_package_manifest_permissions_test.cpp）
  - [x] validation（実装場所: ai_package/include/kadoka/ai_package/manifest_permissions.hpp:ManifestIssueCode / テスト: tests/ai_package_manifest_permissions_test.cpp）
  - [x] round-trip tests（テスト: tests/ai_package_manifest_permissions_test.cpp の serialize_manifest_permissions と deserialize_manifest_permissions の一致検査）
- 仕様（要約）:
  - 実装範囲は「network/filesystem/child process/native lib/env/GPU、CPU/RAM/VRAM/runtime、reason text、schema validation」。
  - PermissionKind は network、filesystem、child_process、native_library、environment、gpu。
  - ResourceKind は cpu_cores、ram_mb、vram_mb、runtime。
- テスト観点:
  - 権限と資源の宣言が round-trip で一致すること。不正な宣言が検出されること。
- 設計書: [AI_PACKAGE_MANIFEST_PERMISSIONS.md](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「manifest」「permission」の rg -l -i: tests/ai_package_manifest_permissions_test.cpp、tests/ai_package_preset_manifest_test.cpp。
  - (3) シンボル rg: ManifestPermissions、PermissionKind、ResourceKind。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/61

### #60 兄弟プロジェクト: 手法移植時のprovenance / license記録形式を追加する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「出典・license・差分を記録する形式を実装する」）
- 目的: 「Othello/Tetris/外部研究から手法を移植する際の出典・license・差分を記録する形式を実装する。」
- 完了条件:
  - [x] record schema/template（実装場所: doc/architecture/METHOD_PORTING_PROVENANCE.md の記録項目 / テスト: なし。文書の検査）
  - [x] doc location（実装場所: doc/architecture/METHOD_PORTING_PROVENANCE.md / テスト: なし）
  - [x] example record（実装場所: doc/architecture/METHOD_PORTING_PROVENANCE.md の「記入例」節。検討中の記録例 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「source repo/issue/reference、license、algorithm name、game-specific changes、adoption/rejection reason」。
- テスト観点:
  - 記録項目が本文の項目を全て含むこと。記入例が項目を満たすこと。
- 設計書: [METHOD_PORTING_PROVENANCE.md](../architecture/METHOD_PORTING_PROVENANCE.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「provenance」の rg -l -i: tools/mistake_collector（SampleProvenance、別の用途）。文書の記録形式は doc/architecture/METHOD_PORTING_PROVENANCE.md。
  - (3) シンボル rg: コードのシンボルは無し（文書の追加）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/60

### #59 兄弟プロジェクト: Runtime / Core / Adapter依存境界を将棋側docへ固定する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「依存原則を将棋側で具体的な依存ルールとして文書化する」）
- 目的: 「兄弟プロジェクトで共有するRuntime/Core/Adapterの依存原則を将棋側で具体的な依存ルールとして文書化する。」
- 完了条件:
  - [x] dependency matrix（実装場所: doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md の「許可する依存方向」表 / テスト: なし）
  - [x] forbidden dependency examples（実装場所: 同文書の「利用してはいけない依存」の列 / テスト: なし）
  - [x] current treeとの対応（実装場所: 同文書の Headless match 等の行で runtime/ のファイルへリンク / テスト: なし）
  - [x] doc/architecture（実装場所: doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「allowed dependency matrix、native/external/script backend位置、headless経路、deterministic seed境界」。
  - 非対象は「他repo変更」。
- テスト観点:
  - 依存表に全ての層が載ること。禁止例が明記されること。現在のツリーとの対応が引けること。
- 設計書: [RUNTIME_CORE_ADAPTER_BOUNDARY.md](../architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「Runtime」「Adapter」の rg -l -i: doc/architecture/RUNTIME_CORE_ADAPTER_BOUNDARY.md（文書）。
  - (3) シンボル rg: 文書の作成のため、コードのシンボルは無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/59

### #58 湯のみコウモリ: 経路付き学習Sample形式とexporterを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「PathHistoryを失わずDataset Poolへ保存できる学習sample形式を実装する」）
- 目的: 「PathHistoryを失わずDataset Poolへ保存できる学習sample形式を実装する。」
- 完了条件:
  - [x] sample schema（実装場所: tools/training_sample/include/kadoka/training_sample/training_sample.hpp:TrainingSample（kSchemaVersion = 1） / テスト: tests/training_sample_test.cpp）
  - [x] exporter（実装場所: tools/training_sample/include/kadoka/training_sample/training_sample.hpp:export_json_lines / テスト: tests/training_sample_test.cpp）
  - [x] round-trip tests（テスト: tests/training_sample_test.cpp。to_json_line と parse_json_line）
- 仕様（要約）:
  - 実装範囲は「position、history、move/candidates、result、model/version、history format version、export」。
  - 経路は from_path_history（ai_package/include/kadoka/ai_package/path_history.hpp の PathHistory）から作る。
- テスト観点:
  - 経路履歴が失われずに往復すること。schema version の検査。
- 設計書: [TRAINING_SAMPLE_V1.md](../training/TRAINING_SAMPLE_V1.md)、[PATH_HISTORY_V1.md](../ai/mine_learning/PATH_HISTORY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「PathHistory」「training_sample」の rg -l -i: tools/training_sample/src/training_sample.cpp、tests/training_sample_test.cpp、tests/path_history_test.cpp。
  - (3) シンボル rg: TrainingSample、from_path_history、export_json_lines。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/58

### #57 湯のみコウモリ: Path-aware candidate evaluator最小実装を作る

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「current position + PathHistoryを入力に候補手評価を返す最小モデル境界を実装する」）
- 目的: 「current position + PathHistoryを入力に候補手評価を返す最小モデル境界を実装する。」
- 完了条件:
  - [ ] evaluator（未実装 / テスト: なし）
  - [ ] path input（未実装 / テスト: なし）
  - [ ] fallback（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「evaluator I/F、history feature hook、empty-model fallback、candidate ranking」。
  - PathHistory 自体は ai_package/include/kadoka/ai_package/path_history.hpp に存在するが、評価器は無い。
- テスト観点:
  - 経路を入力に候補を順位付けすること。空のモデルで fallback すること。
- 設計書: [PATH_HISTORY_V1.md](../ai/mine_learning/PATH_HISTORY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「PathHistory」「path_history」の rg -l -i: 経路履歴の実装と試験のみ。評価器は無し。
  - (3) シンボル rg: PathHistory、FullMovePathHistory（ai_package/include/kadoka/ai_package/path_history.hpp）。評価器のシンボルは無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/57

### #56 賢者メリースライム: time / con / inf 推論停止Policyを実装する

- 確認日: 2026-12-17
- 分類: 強さ＋別の目的（根拠: 「time limit・convergence・full inferenceの停止条件を共通化する」。共通化は別の目的）
- 目的: 「time limit・convergence・full inferenceの停止条件を共通化する。」
- 完了条件:
  - [ ] 3 modes（未確認のため未実装扱い。StopKind に Time、InferenceCount、Confidence はあるが、本文の inf（制限なし）モードは確認できず / テスト: tests/ai_package_inference_stop_policy_test.cpp）
  - [ ] cancellation（未実装 / テスト: なし。inference_stop_policy.hpp に cancel の記述は無し）
  - [ ] tests（本文の3モードと cancellation の検査は未確認 / テスト: tests/ai_package_inference_stop_policy_test.cpp は既存の停止方針の検査のみ）
- 仕様（要約）:
  - 実装範囲は「StopPolicy I/F、deadline、convergence criteria hook、implementation-limit inf mode、cancellation」。
  - 既存の InferenceStopPolicy（ai_package/include/kadoka/ai_package/inference_stop_policy.hpp）と接続する方針が本文の詳細設計にある。
- テスト観点:
  - 時間、収束、推論上限の3モードが動くこと。外部の cancel が受けられること。
- 設計書: [AI_PACKAGE_INFERENCE_STOP_POLICY.md](../specifications/AI_PACKAGE_INFERENCE_STOP_POLICY.md)、[SAGE_COMPOSITION_V1.md](../specifications/SAGE_COMPOSITION_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「Stop」「stop_policy」の rg -l -i: ai_package/include/kadoka/ai_package/inference_stop_policy.hpp、tests/ai_package_inference_stop_policy_test.cpp、tools/usi_engine/main.cpp。
  - (3) シンボル rg: InferenceStopPolicy、StopKind、ConfidenceStopEvaluator。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/56

### #55 賢者メリースライム: 評価値近似候補Randomizerを実装する

- 確認日: 2026-12-17
- 分類: 強さ＋別の目的（根拠: 「評価値が閾値内の近似候補だけにランダム性を適用する」。ランダム性は別の目的）
- 目的: 「評価値が閾値内の近似候補だけにランダム性を適用する。」
- 完了条件:
  - [x] randomizer component（実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp:NearBestRandomizer / テスト: tests/move_selector_test.cpp）
  - [x] zero mode（実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp:NearBestRandomizer の rate が 0 の場合 / テスト: tests/move_selector_test.cpp）
  - [x] seed replay（実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp:NearBestRandomizer(double threshold, double rate, std::uint64_t seed) / テスト: tests/move_selector_test.cpp）
  - [x] tests（テスト: tests/move_selector_test.cpp）
- 仕様（要約）:
  - 実装範囲は「threshold、weighting、randomizer=0、fixed seed、明確差では不発」。
  - 閾値は 0 以上の有限値、確率 rate は 0 以上 1 以下。seed で乱数源を初期化する。
- テスト観点:
  - rate が 0 のとき決定的になること。同じ seed で同じ結果になること。明確な差では不発になること。
- 設計書: [MOVE_SELECTOR_V1.md](../training/MOVE_SELECTOR_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「randomizer」「NearBest」の rg -l -i: tools/move_selector/src/move_selector.cpp、tests/move_selector_test.cpp。
  - (3) シンボル rg: NearBestRandomizer、MoveSelector。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/55

### #54 かたいやつ: worst-case / CVaR Risk Search Strategyを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「平均値より厳しい応手を重視するrisk-aware探索を交換可能にする」。安全性の観点）
- 目的: 「平均値より厳しい応手を重視するrisk-aware探索を交換可能にする。」
- 完了条件:
  - [x] strategy I/F（実装場所: tools/risk_search/include/kadoka/risk_search/risk_search_strategy.hpp:RiskSearchStrategy / テスト: tests/risk_search_strategy_test.cpp）
  - [x] 2 strategies（実装場所: tools/risk_search/include/kadoka/risk_search/risk_search_strategy.hpp:WorstCaseStrategy、CvarStrategy / テスト: tests/risk_search_strategy_test.cpp）
  - [x] tests（テスト: tests/risk_search_strategy_test.cpp）
- 仕様（要約）:
  - 実装範囲は「RiskSearchStrategy、worst-case reference、CVaR reference、BadMoveEvaluator接続」。
  - BadMoveEvaluator は未実装（#15）のため、接続は未確認。完了条件には含まれない。
- テスト観点:
  - worst-case と CVaR の値が本文の定義どおりになること。
- 設計書: [RISK_SEARCH_STRATEGY_V1.md](../training/RISK_SEARCH_STRATEGY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「RiskSearch」「risk_search」の rg -l -i: tools/risk_search/src/risk_search_strategy.cpp、tests/risk_search_strategy_test.cpp。
  - (3) シンボル rg: RiskSearchStrategy、WorstCaseStrategy、CvarStrategy、select_safest。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/54

### #53 かたいやつ: n-step collapse blame assignmentを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「数手後の大崩壊から原因候補手へ遡ってblameを付与する」）
- 目的: 「数手後の大崩壊から原因候補手へ遡ってblameを付与する。」
- 完了条件:
  - [x] blame assignment（実装場所: tools/blame/include/kadoka/blame/blame_assignment.hpp:assign_blame / テスト: tests/kadoka_blame_test.cpp）
  - [x] configurable horizon（実装場所: tools/blame/include/kadoka/blame/blame_assignment.hpp:BlameConfig::horizon / テスト: tests/kadoka_blame_test.cpp）
  - [x] tests（テスト: tests/kadoka_blame_test.cpp）
- 仕様（要約）:
  - 実装範囲は「horizon、discount/weight、collapse event、source move attribution」。
  - horizon は 1 以上。崩壊より前で horizon 手以内の手に責任を配る。
- テスト観点:
  - horizon の設定が効くこと。崩壊の原因候補手に責任が配られること。
- 設計書: [BLAME_ASSIGNMENT_V1.md](../training/BLAME_ASSIGNMENT_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「blame」の rg -l -i: tools/blame/src/blame_assignment.cpp、tests/kadoka_blame_test.cpp。
  - (3) シンボル rg: assign_blame、BlameConfig、CollapseEvent。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/53

### #52 かたいやつ: 悪手ラベル生成器v1を実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「評価急落・駒損・王安全度低下等から悪手教師候補を生成する」）
- 目的: 「評価急落・駒損・王安全度低下等から悪手教師候補を生成する。」
- 完了条件:
  - [x] label generator v1（実装場所: tools/bad_move_label/include/kadoka/training/bad_move_label.hpp:generate_bad_move_labels / テスト: tests/bad_move_label_test.cpp）
  - [x] threshold config（実装場所: tools/bad_move_label/include/kadoka/training/bad_move_label.hpp:BadMoveThresholds、validate_thresholds / テスト: tests/bad_move_label_test.cpp）
  - [x] tests（実装場所: tests/bad_move_label_test.cpp / テスト: tests/bad_move_label_test.cpp）
- 仕様（要約）:
  - 実装範囲は「label input/output、eval drop、material loss、king safety drop、confidence、provenance」。
  - 非対象は「n-step blame、学習本体」。
- テスト観点:
  - 評価急落、駒損、王安全度低下から教師候補が出ること。閾値設定が効くこと。
- 設計書: [BAD_MOVE_LABEL_GENERATOR_V1.md](../training/BAD_MOVE_LABEL_GENERATOR_V1.md)、[MISTAKE_COLLECTOR_V1.md](../training/MISTAKE_COLLECTOR_V1.md)（関連）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「label」「eval drop」の rg -l -i: 該当なし。
  - (3) シンボル rg: 悪手ラベル生成器のシンボルは無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/52

### #51 公式モデル: Auto Tuning Strategy共通I/Fを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「交換可能なAuto Tuning境界を実装する」）
- 目的: 「探索・Dataset source weight等のハイパーパラメータ候補を生成する交換可能なAuto Tuning境界を実装する。」
- 完了条件:
  - [x] strategy I/F（実装場所: tools/auto_tuning/include/kadoka/tuning/auto_tuning.hpp:TuningStrategy / テスト: tests/kadoka_auto_tuning_test.cpp）
  - [x] reference implementation（実装場所: tools/auto_tuning/include/kadoka/tuning/auto_tuning.hpp:RandomSearchStrategy、GridSearchStrategy / テスト: tests/kadoka_auto_tuning_test.cpp）
  - [x] deterministic tests（テスト: tests/kadoka_auto_tuning_test.cpp）
- 仕様（要約）:
  - 実装範囲は「parameter space、candidate config generation、objective result input、seed、reference random/grid strategy」。
  - 型は ParameterSpec、ParameterSpace、CandidateConfig、ObjectiveResult。
- テスト観点:
  - 同じ seed で候補が決定的に出ること。grid と random が設定どおり動くこと。
- 設計書: [AUTO_TUNING_STRATEGY_V1.md](../training/AUTO_TUNING_STRATEGY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「AutoTun」「auto_tuning」の rg -l -i: tools/auto_tuning/src/auto_tuning.cpp、tests/kadoka_auto_tuning_test.cpp。
  - (3) シンボル rg: TuningStrategy、RandomSearchStrategy、GridSearchStrategy。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/51

### #50 公式モデル: Champion / Candidate 評価ゲートを実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「CandidateをChampionとの評価結果で昇格判定する」）
- 目的: 「公式モデルを無条件更新せず、CandidateをChampionとの評価結果で昇格判定する。」
- 完了条件:
  - [x] gate API（実装場所: tools/kadoka_best/include/kadoka/best/champion_gate.hpp:evaluate_champion_gate / テスト: tests/champion_gate_test.cpp）
  - [x] configurable promotion rule（実装場所: tools/kadoka_best/include/kadoka/best/champion_gate.hpp:PromotionRule、GatePolicy / テスト: tests/champion_gate_test.cpp）
  - [x] history persistence（実装場所: tools/kadoka_best/include/kadoka/best/champion_gate.hpp:ChampionGateHistory、serialize_champion_gate_history / テスト: tests/champion_gate_test.cpp）
  - [x] tests（テスト: tests/champion_gate_test.cpp）
- 仕様（要約）:
  - 実装範囲は「candidate/champion metadata、evaluation result input、promotion rule interface、promote/reject、history」。
  - 非対象は「対局生成、auto tuning探索」。
- テスト観点:
  - 昇格と棄却が規則どおりになること。履歴が保存と読込で一致すること。
- 設計書: [CHAMPION_GATE.md](../specifications/CHAMPION_GATE.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「champion」の rg -l -i: tools/kadoka_best/src/champion_gate.cpp、tests/champion_gate_test.cpp。
  - (3) シンボル rg: evaluate_champion_gate、GateDecision、ChampionGateHistory。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/50

### #49 Dataset Pool: raw datasetから派生Datasetを生成するTransformer I/Fを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「同じraw dataからtactical/endgame/rare等の派生Datasetを作る共通境界を実装する」）
- 目的: 「同じraw dataからtactical/endgame/rare等の派生Datasetを作る共通境界を実装する。」
- 完了条件:
  - [x] transformer（実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_transformer.hpp:DatasetTransformer / テスト: tests/dataset_transformer_test.cpp）
  - [x] parent provenance（実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_transformer.hpp:DatasetProvenance（parent_dataset） / テスト: tests/dataset_transformer_test.cpp）
  - [x] reference implementation（実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_transformer.hpp:DedupeByKeyTransformer、FieldFilterTransformer / テスト: tests/dataset_transformer_test.cpp）
  - [x] tests（テスト: tests/dataset_transformer_test.cpp）
- 仕様（要約）:
  - 実装範囲は「Transformer I/F、parent_dataset provenance、reference filter transformer」。
  - 段階は DatasetTransformerPipeline でつなぐ。
- テスト観点:
  - 親 dataset の provenance が残ること。reference の filter が本文どおりに動くこと。
- 設計書: [DATASET_TRANSFORMER.md](../specifications/DATASET_TRANSFORMER.md)、[DATASET_REGISTRY_V1.md](../training/DATASET_REGISTRY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「Transformer」「pipeline」の rg -l -i: tools/dataset_registry/src/dataset_transformer.cpp、tests/dataset_transformer_test.cpp。
  - (3) シンボル rg: DatasetTransformer、FieldFilterTransformer、DatasetProvenance。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/49

### #48 Dataset Pool: Dataset Recipe Resolverを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「複数Dataset IDと混合比から学習用入力ストリームを構成する」）
- 目的: 「複数Dataset IDと混合比から学習用入力ストリームを構成する。」
- 完了条件:
  - [x] resolver（実装場所: tools/dataset_registry/include/kadoka/dataset/dataset_recipe_resolver.hpp:DatasetRecipe、DatasetResolveResult / テスト: tests/dataset_recipe_resolver_test.cpp）
  - [ ] weighted selection（未実装: 重みの正規化（normalized_weight）までは確認。学習用入力ストリームからの重み付き選択は未確認のため未実装扱い / テスト: tests/dataset_recipe_resolver_test.cpp / テスト: なし）
  - [x] deterministic tests（テスト: tests/dataset_recipe_resolver_test.cpp）
- 仕様（要約）:
  - 実装範囲は「weights validation、source limit、seed、recipe hash、missing dataset error」。
  - エラーは missing_source、invalid_weight、invalid_weight_sum。混合比は有限かつ正の値。
- テスト観点:
  - 重みの検証。存在しない dataset のエラー。同じ入力で同じ結果になること。
- 設計書: [DATASET_RECIPE_RESOLVER.md](../specifications/DATASET_RECIPE_RESOLVER.md)、[DATASET_REGISTRY_V1.md](../training/DATASET_REGISTRY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「recipe」「resolver」の rg -l -i: tools/dataset_registry/src/dataset_recipe_resolver.cpp、tests/dataset_recipe_resolver_test.cpp。
  - (3) シンボル rg: DatasetRecipe、DatasetResolveErrorCode、ResolvedDatasetPlan。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/48

### #47 Tuned Tree: 探索ログをKadoka Best教師候補形式へ出力する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「探索過程を学習資産として保存できるexporterを実装する」）
- 目的: 「探索過程を学習資産として保存できるexporterを実装する。」
- 完了条件:
  - [ ] exporter（未実装 / テスト: なし）
  - [ ] provenance（未実装 / テスト: なし）
  - [ ] schema tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「position、candidates、visits、prior、post-search value、depth、result、algorithm/version」。
  - 探索木は tools/pure_tree/include/kadoka/tree/pure_tree.hpp（PureTree）にあるが、出力の exporter は無い。
- テスト観点:
  - 出力 schema が本文の項目を満たすこと。provenance が残ること。
- 設計書: 未作成（関連: [PURE_TREE_V1.md](../ai/tree/PURE_TREE_V1.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「export」「tree」の rg -l -i: tools/pure_tree、tools/tree_strategy。exporter は無し。
  - (3) シンボル rg: PureTree、PureTreeNode（exporter は無し）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/47

### #46 Tuned Tree: source別統計をノード/エッジへ保持する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「self / league / external / human等の統計を混同せず保持する」）
- 目的: 「self / league / external / human等の統計を混同せず保持する。」
- 完了条件:
  - [ ] source-separated stats（未実装 / テスト: なし）
  - [ ] aggregate API（未実装 / テスト: なし）
  - [ ] persistence（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「source category、source visits/wins/losses/value、aggregate view」。
  - PureTreeNode と PureTreeEdge（tools/pure_tree/include/kadoka/tree/pure_tree.hpp）に source 別の統計は確認できず。
- テスト観点:
  - source 別の統計が混ざらないこと。合計の集計 API が正しいこと。保存と再読込。
- 設計書: 未作成（関連: [PURE_TREE_V1.md](../ai/tree/PURE_TREE_V1.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「source」「stats」の rg -l -i: 該当する統計は無し。
  - (3) シンボル rg: PureTreeNode、PureTreeEdge（source 別の項目は無し）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/46

### #45 Tuned Tree: UCT/PUCT交換可能な探索Strategy I/Fを実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「Pure Tree上で探索戦略を交換できるTuned Treeの探索境界を実装する」）
- 目的: 「Pure Tree上で探索戦略を交換できるTuned Treeの探索境界を実装する。」
- 完了条件:
  - [x] strategy I/F（実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp:TreeSearchStrategy / テスト: tests/tree_search_strategy_test.cpp）
  - [x] UCT reference（実装場所: tools/tree_strategy/include/kadoka/tree_strategy/tree_search_strategy.hpp:UctStrategy / テスト: tests/tree_search_strategy_test.cpp）
  - [x] tests（テスト: tests/tree_search_strategy_test.cpp）
- 仕様（要約）:
  - 実装範囲は「TreeSearchStrategy、UCT reference、PUCT用prior hook、visit/value update」。PUCT は PuctStrategy として同ファイルにある。
  - 非対象は「Policy/Value学習、Auto Tuning」。
- テスト観点:
  - UCT で子を選ぶこと。visit と value の更新（backup）が正しいこと。
- 設計書: [TREE_SEARCH_STRATEGY_V1.md](../training/TREE_SEARCH_STRATEGY_V1.md)、[PURE_TREE_V1.md](../ai/tree/PURE_TREE_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「UCT」「PUCT」「tree_strategy」の rg -l -i: tools/tree_strategy/src、tests/tree_search_strategy_test.cpp。
  - (3) シンボル rg: TreeSearchStrategy、UctStrategy、PuctStrategy、backup。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/45

### #44 AI作成ツール: Move Selector共通I/Fを実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「学習出力から着手へ変換するSelectorを差し替え可能にする」）
- 目的: 「学習出力から着手へ変換するSelectorを差し替え可能にする。」
- 完了条件:
  - [x] Selector I/F（実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp:MoveSelector / テスト: tests/move_selector_test.cpp）
  - [x] 2実装（実装場所: tools/move_selector/include/kadoka/move_selector/move_selector.hpp:ArgmaxSelector、TopKSelector / テスト: tests/move_selector_test.cpp）
  - [x] deterministic tests（テスト: tests/move_selector_test.cpp。TopKSelector は seed で初期化）
- 仕様（要約）:
  - 実装範囲は「argmax、top-k/thresholdのうち最低2方式、seed、fallback」。
  - FallbackSelector もある。
- テスト観点:
  - argmax と top-k が本文どおりに動くこと。seed が同じなら同じ手になること。
- 設計書: [MOVE_SELECTOR_V1.md](../training/MOVE_SELECTOR_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「Selector」「move_selector」の rg -l -i: tools/move_selector/src/move_selector.cpp、tests/move_selector_test.cpp。
  - (3) シンボル rg: MoveSelector、ArgmaxSelector、TopKSelector、FallbackSelector。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/44

### #43 AI作成ツール: Trainer共通I/Fとreference trainerを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「学習方式を差し替え可能にするTrainer境界を実装する」）
- 目的: 「学習方式を差し替え可能にするTrainer境界を実装する。」
- 完了条件:
  - [x] Trainer I/F（実装場所: tools/reference_trainer/include/kadoka/training/reference_trainer.hpp:Trainer / テスト: tests/reference_trainer_test.cpp）
  - [x] config（実装場所: tools/reference_trainer/include/kadoka/training/reference_trainer.hpp:ReferenceTrainerConfig / テスト: tests/reference_trainer_test.cpp）
  - [x] reference implementation（実装場所: tools/reference_trainer/include/kadoka/training/reference_trainer.hpp:LinearSgdTrainer / テスト: tests/reference_trainer_test.cpp）
  - [x] tests（テスト: tests/reference_trainer_test.cpp）
- 仕様（要約）:
  - 実装範囲は「train/evaluate/checkpoint hook、TrainingConfig、reference dummy/simple trainer」。
  - 非対象は「個別高度学習手法」。
  - 学習の hook は train_epoch、predict（評価）、save_state と restore_state（checkpoint）。
- テスト観点:
  - 学習、評価、checkpoint の保存と復元が動くこと。
- 設計書: [REFERENCE_TRAINER_V1.md](../training/REFERENCE_TRAINER_V1.md)、[TRAINER_V1.md](../training/TRAINER_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「trainer」の rg -l -i: tools/reference_trainer/src/reference_trainer.cpp、tests/reference_trainer_test.cpp、tools/trainer_v1。
  - (3) シンボル rg: Trainer、LinearSgdTrainer、ReferenceTrainerConfig。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/43

### #42 AI作成ツール: train/validation/test 分割器を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「前処理済みrecordを再現可能にtrain/validation/testへ分割する」）
- 目的: 「前処理済みrecordを再現可能にtrain/validation/testへ分割する。」
- 完了条件:
  - [x] splitter API（実装場所: tools/dataset_split/include/kadoka/dataset/dataset_splitter.hpp:split_by_game / テスト: tests/kadoka_dataset_splitter_test.cpp）
  - [x] leakage guard（実装場所: tools/dataset_split/include/kadoka/dataset/dataset_splitter.hpp:split_by_game（game 単位）、validate_split_result / テスト: tests/kadoka_dataset_splitter_test.cpp）
  - [x] deterministic tests（テスト: tests/kadoka_dataset_splitter_test.cpp。SplitResult の seed を検査）
- 仕様（要約）:
  - 実装範囲は「seed固定、比率設定、game単位リーク防止、manifest保存」。
  - 比率は SplitRatios、結果は SplitResult と to_manifest_json。
- テスト観点:
  - 同じ seed と比率で同じ分割になること。同じ game が複数の分割に入らないこと。
- 設計書: [DATASET_SPLITTER_V1.md](../training/DATASET_SPLITTER_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「split」「leakage」の rg -l -i: tools/dataset_split/src/dataset_splitter.cpp、tests/kadoka_dataset_splitter_test.cpp。
  - (3) シンボル rg: split_by_game、SplitRatios、SplitResult。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/42

### #41 AI作成ツール: 前処理Pipeline v1を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「ParsedRecordを学習用recordへ変換する前処理pipelineを実装する」）
- 目的: 「ParsedRecordを学習用recordへ変換する前処理pipelineを実装する。」
- 完了条件:
  - [ ] composable preprocessors（未実装 / テスト: なし）
  - [ ] config round-trip（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「invalid除外、重複除去、手番正規化、局面展開、pipeline config保存」。
  - 非対象は「trainer、GUI」。
  - 入力の ParsedRecord は tools/training_parser/include/kadoka/training/parser.hpp にある。
- テスト観点:
  - invalid の除外、重複の除去、手番の正規化が本文どおりに動くこと。設定の保存と読込が一致すること。
- 設計書: [TRAINING_PARSER_V1.md](../training/TRAINING_PARSER_V1.md)（入力側。前処理の設計書は未作成）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「preprocess」「dedupe」の rg -l -i: 該当する前処理は無し。
  - (3) シンボル rg: ParsedRecord（入力）。前処理の型は無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/41

### #40 Model Hub: モデルdownload / hash検証 / retryを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「Model Registryへ外部モデルを取得するdownload coreを実装する」）
- 目的: 「Model Registryへ外部モデルを取得するdownload coreを実装する。」
- 完了条件:
  - [ ] download（未実装 / テスト: なし。model_registry.hpp の source_kind は文字列の検証のみ）
  - [ ] hash verify（未実装 / テスト: なし）
  - [ ] retry（未実装 / テスト: なし）
  - [ ] atomic install（未実装 / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「download、progress callback、temporary file、hash検証、retry、atomic install」。
  - 非対象は「Security sandbox、GUI」。
- テスト観点:
  - 取得、hash 不一致の拒否、retry、途中失敗時に install されないこと。
- 設計書: [MODEL_REGISTRY_V1.md](../model_hub/MODEL_REGISTRY_V1.md)（関連。download の設計書は未作成）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「download」の rg -l -i: tools/model_registry（source_kind の文字列のみ）。tools/engine_installer/install_engines.py は別の機能。
  - (3) シンボル rg: LocalModelRegistry、validate_manifest（download 処理は無し）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/40

### #39 Training Checkpoint: periodic/latest/best 管理を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「checkpoint core上にlatest・定期保存・bestの管理を追加する」）
- 目的: 「checkpoint core上にlatest・定期保存・bestの管理を追加する。」
- 完了条件:
  - [x] latest（実装場所: tools/checkpoint_manager/include/kadoka/training/checkpoint_manager.hpp:CheckpointManager::save_latest / テスト: tests/checkpoint_manager_test.cpp）
  - [x] periodic（実装場所: tools/checkpoint_manager/include/kadoka/training/checkpoint_manager.hpp:CheckpointManager::save_periodic / テスト: tests/checkpoint_manager_test.cpp）
  - [x] best pointer（実装場所: tools/checkpoint_manager/include/kadoka/training/checkpoint_manager.hpp:CheckpointManager::consider_best、best_path / テスト: tests/checkpoint_manager_test.cpp）
  - [x] retention tests（テスト: tests/checkpoint_manager_test.cpp の periodic retention の検査）
- 仕様（要約）:
  - 実装範囲は「retention policy、latest、periodic、best metadata、safe replacement」。
  - 非対象は「best判定アルゴリズム自体」。
  - periodic_keep で保持する数を指定する。
- テスト観点:
  - 保持数を超えた periodic が削除されること。latest と best が正しく指されること。
- 設計書: [CHECKPOINT_MANAGER_V1.md](../training/CHECKPOINT_MANAGER_V1.md)、[TRAINING_CHECKPOINT_V1.md](../training/TRAINING_CHECKPOINT_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「checkpoint」の rg -l -i: tools/checkpoint_manager、tests/checkpoint_manager_test.cpp。
  - (3) シンボル rg: CheckpointManager、save_latest、save_periodic、consider_best。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/39

### #38 Multi-engine Relabeling: バッチ実行と計算予算制御を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「複数sampleの再評価をbatch実行し、上限計算資源内で停止できるようにする」）
- 目的: 「複数sampleの再評価をbatch実行し、上限計算資源内で停止できるようにする。」
- 完了条件:
  - [x] batch queue（実装場所: tools/relabeler/include/kadoka/relabel/batch.hpp:RelabelBatchQueue、evaluate_relabel_batch / テスト: tests/kadoka_relabel_batch_test.cpp）
  - [x] budget stop（実装場所: tools/relabeler/include/kadoka/relabel/batch.hpp:RelabelBatchRequest（max_samples、max_time、max_nodes）、RelabelBatchStop / テスト: tests/kadoka_relabel_batch_test.cpp）
  - [x] partial result persistence（実装場所: tools/relabeler/include/kadoka/relabel/batch_file_store.hpp:RelabelBatchFileStore / テスト: tests/kadoka_relabel_batch_test.cpp）
  - [x] tests（テスト: tests/kadoka_relabel_batch_test.cpp）
- 仕様（要約）:
  - 実装範囲は「queue、max samples/time/nodes、partial success、resume cursor」。
  - 非対象は「単一sample relabelロジック」。
  - 再開位置は RelabelBatchCursor。
- テスト観点:
  - 上限に達した時点で止まり、途中結果が残ること。cursor から再開できること。
- 設計書: [MULTI_ENGINE_RELABELING_V1.md](../ai/MULTI_ENGINE_RELABELING_V1.md)、[RELABEL_BATCH_V1.md](../ai/RELABEL_BATCH_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「relabel」「batch」の rg -l -i: tools/relabeler/src/batch.cpp、tests/kadoka_relabel_batch_test.cpp。
  - (3) シンボル rg: RelabelBatchRequest、RelabelBatchCursor、evaluate_relabel_batch。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/38

### #36 AIリーグ: Match Result Store とGameRecord出力を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「対局結果を保存し、共通GameRecordへ接続する」）
- 目的: 「対局結果を保存し、共通GameRecordへ接続する。」
- 完了条件:
  - [x] result store（実装場所: tools/match_result_store/include/kadoka/match_result_store/match_result_store.hpp:MatchResultStore / テスト: tests/match_result_store_test.cpp。ai_league の RatingStore は別の保存）
  - [x] GameRecord link（実装場所: tools/match_result_store/include/kadoka/match_result_store/match_result_store.hpp:MatchRecord::record_reference / テスト: tests/match_result_store_test.cpp）
  - [x] tests（実装場所: tests/match_result_store_test.cpp / テスト: tests/match_result_store_test.cpp）
- 仕様（要約）:
  - 実装範囲は「match id、participants、先後、time config、result、record reference、再読込」。
  - 非対象は「対局実行そのもの」。
- テスト観点:
  - 対局結果が保存され、再読込で一致すること。GameRecord への参照が残ること。
- 設計書: [MATCH_RESULT_STORE_V1.md](../specifications/MATCH_RESULT_STORE_V1.md)、[GAME_HISTORY_RECORD.md](../specifications/GAME_HISTORY_RECORD.md)（関連）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「MatchResult」「match_result」の rg -l -i: 該当する Store は無し。
  - (3) シンボル rg: RatingStore（tools/ai_league/include/kadoka/league/rating_store.hpp）は別の目的。MatchOutcome は champion_gate の内部型。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/36

### #24 AI Package Security Checker: manifest要求権限とPolicyの判定を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「AI Packageの要求権限とユーザーSecurity Policyを照合するSecurity Checkerを実装する」）
- 目的: 「Model Hub / AI Package Manager側で、AI Packageの要求権限とユーザーSecurity Policyを照合するSecurity Checkerを実装する。」
- 完了条件:
  - [x] Policy model（実装場所: tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp:SecurityProfile / テスト: tests/model_hub_security_profile_test.cpp。判定語は allow、deny、ask。本文の restricted に対応する語かは本文に記載なし）
  - [x] checker（実装場所: tools/model_registry/include/kadoka/model_registry/security_view.hpp:build_security_view / テスト: tests/model_hub_security_view_test.cpp）
  - [x] reason codes（実装場所: tools/model_registry/include/kadoka/model_registry/security_view.hpp:DenialCode / テスト: tests/model_hub_security_view_test.cpp）
  - [x] tests（テスト: tests/model_hub_security_profile_test.cpp、tests/model_hub_security_view_test.cpp、tests/ai_package_manifest_permissions_test.cpp）
  - [ ] doc/security（未実装: doc/security は未作成。代替の doc/specifications/MODEL_HUB_SECURITY_PROFILE.md は存在するが、Issue の文言どおりの場所ではない / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「requested permissions入力、strict/standard/permissive/custom、allow/restricted/deny、denied permission reason codes、resource requirementとの照合、official/verified/unverified/blocked のtrust level入力、machine-readable result」。
  - 組み込みプロファイルは strict、standard、permissive。custom は SecurityProfileStore で設定する。
  - trust level は TrustLevel（official、verified、unverified、blocked）。
  - 非対象は「OS sandbox、package download、hash/signature検証、Model Hub UI」。
- テスト観点:
  - 各プロファイル、custom の上書き、blocked、資源超過、不足権限の列挙。
- 設計書: [MODEL_HUB_SECURITY_PROFILE.md](../specifications/MODEL_HUB_SECURITY_PROFILE.md)、[AI_PACKAGE_MANIFEST_PERMISSIONS.md](../specifications/AI_PACKAGE_MANIFEST_PERMISSIONS.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「security」「trust」の rg -l -i: tools/model_registry/include/kadoka/model_registry/model_hub_security_profile.hpp、model_hub_trust_store.hpp、security_view.hpp。
  - (3) シンボル rg: SecurityProfile、ProfileDecision、TrustLevel、DenialCode。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/24

### #22 兄弟プロジェクト共通メタデータ項目を定義し文書化する

- 確認日: 2026-12-28
- 分類: 基盤・ツール（根拠: 「兄弟プロジェクトへ移植可能な契約として文書化する」）
- 目的: 「Shougi / Othello / TetrisのAI package/model metadataで共通利用する項目を将棋側に定義し、兄弟プロジェクトへ移植可能な契約として文書化する。」
- 完了条件:
  - [x] metadata common schema draft（実装場所: doc/specifications/AI_MODEL_METADATA.md と doc/specifications/AIモデルメタデータ.md の kadoka.ai_metadata.v1。model_name、format_version、runtime_requirements、search_config、training_recipe、dataset_provenance、benchmark_results、license、created_at を含む / テスト: tests/family_metadata_test.py の test_required_fields_and_game、test_optional_types）
  - [x] game-specific extension point（実装場所: 同文書の game_extension、tools/family_metadata/script/validate_metadata.py の許可項目 / テスト: tests/family_metadata_test.py の test_game_extension_and_unknown_fields_are_allowed、test_game_extension_must_be_object）
  - [x] provenance/license field（実装場所: 同文書の dataset_provenance と license / テスト: tests/family_metadata_test.py の test_license_object_and_string、test_provenance_requires_dataset_id）
  - [x] docに兄弟repoとの対応表（実装場所: doc/specifications/AIモデルメタデータ.md の「兄弟repoの対応表」節 / テスト: なし（文書））
  - [x] 将棋既存manifestとの整合確認（実装場所: tools/family_metadata/script/validate_metadata.py の check_manifest_consistency、CI の --manifest 付き検査 / テスト: tests/family_metadata_test.py の test_bundled_metadata_matches_bundled_manifest、test_manifest_mismatch_reports_each_field、test_missing_values_are_not_compared）
- 仕様（要約）:
  - 共通候補は model_name/version、architecture、format_version、game、runtime_requirements、search_config、training_recipe、dataset_provenance、seed/deterministic settings、benchmark_results、license、created_at。
  - 非対象は「他repoへの実装、探索手法の移植、Runtime統一、CI統一」。
- テスト観点:
  - 共通項目の文書と将棋既存 manifest が矛盾しないこと。
- 設計書: [AI_MODEL_METADATA.md](../specifications/AI_MODEL_METADATA.md)、[SIBLING_PROJECT_ALIGNMENT.md](../architecture/SIBLING_PROJECT_ALIGNMENT.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「metadata」「sibling」の rg -l -i: doc 側のみ。コードの対応は確認できず。
  - (3) 既存 manifest との整合: models/examples/model_manifest_v1.json（kadoka.model_manifest.v1）と validate_metadata.py の check_manifest_consistency で、重複項目（META120〜META126）の一致を検査する。C++ の ModelManifest（tools/model_registry/include/kadoka/model_registry/model_registry.hpp）は同じ schema を読み書きする。metadata を package に同梱して取得・登録する経路は未接続（依存: #10）。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/22

### #16 賢者メリースライム: コンポーネント統合I/Fと決定論モードを実装する

- 確認日: 2026-12-17
- 分類: 強さ（根拠: 「評価関数・ML・定跡・探索等を交換可能な部品として統合できる最小Engine骨格を実装する」）
- 目的: 「賢者メリースライムが評価関数・ML・定跡・探索等を交換可能な部品として統合できる最小Engine骨格を実装する。」
- 完了条件:
  - [ ] engine skeleton（未実装 / テスト: なし。MerrySlimeEngine は見つからず）
  - [ ] component aggregation（未実装 / テスト: なし）
  - [ ] deterministic mode（未実装 / テスト: なし。NearBestRandomizer の seed は部品レベルのみ）
  - [ ] tests（未実装 / テスト: なし）
  - [ ] doc/ai（未実装: doc/ai に該当の設計書は無し。賢者の構成は [SAGE_COMPOSITION_V1.md](../specifications/SAGE_COMPOSITION_V1.md)、強さ目標は [SAGE_STRENGTH_TARGET.md](../specifications/SAGE_STRENGTH_TARGET.md) / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「component interfaces、candidate aggregation、common score normalization boundary、randomizer設定、randomizer=0 deterministic path、fixed seed support、SearchLimitsを受ける入口」。
  - 詳細設計では既存部品（AlphaBetaSearch、ScoreFusion、OpeningProvider、MoveSelector、TreeSearchStrategy、RiskSearchStrategy）への接続が方針として書かれている。
- テスト観点:
  - 部品の差し替え。randomizer=0 の再現性。固定 seed の再現性。明確な評価差では randomizer が働かないこと。
- 設計書: [SAGE_COMPOSITION_V1.md](../specifications/SAGE_COMPOSITION_V1.md)、[SEARCH_REQUEST_V1.md](../specifications/SEARCH_REQUEST_V1.md)、[ALPHA_BETA_SEARCH_V1.md](../ai/tree/ALPHA_BETA_SEARCH_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「メリースライム」「merry」の rg -l -i: 該当なし。
  - (3) シンボル rg: MerrySlimeEngine は無し。部品として AlphaBetaSearch（tools/alpha_beta/include/kadoka/alpha_beta/alpha_beta_search.hpp）、ScoreFusion、MoveSelector が存在する。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/16

### #15 かたいやつ: Badness / Risk evaluator 共通I/Fを実装する

- 確認日: 2026-12-17
- 分類: 強さ以外（根拠: 「危険な手を除外するAI」「破滅する手を消し続ける」。本文の設計原則）
- 目的: 「公式AI「かたいやつ」の核となる、合法手ごとの Badness / Risk / Collapse を返す交換可能な評価I/Fを実装する。」
- 完了条件:
  - [ ] `BadMoveEvaluator` 共通I/Fを実装（未実装 / テスト: なし）
  - [ ] `BadMoveScore` の値域・意味・validationを固定（未実装 / テスト: なし）
  - [ ] reference `RuleBasedBadMoveEvaluator` を実装（未実装 / テスト: なし）
  - [ ] safety / least-bad selection helperを実装（未実装 / テスト: なし）
  - [ ] all moves unsafe時にleast-badを返す（未実装 / テスト: なし）
  - [ ] Risk Searchとの接続境界を文書化（未実装 / テスト: なし）
  - [ ] Mistake Collector / Blame Assignmentとの学習フローを文書化（未実装 / テスト: なし）
  - [ ] deterministic behaviorを保証（未実装 / テスト: なし）
  - [ ] unit testsを追加（未実装 / テスト: なし）
  - [ ] CMake / CTestへ登録（未実装 / テスト: なし）
  - [ ] `doc/ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md` を追加（未実装: 未作成 / テスト: なし）
- 仕様（要約）:
  - 値域は badness、risk、collapse、confidence とも [0, 1]。NaN、infinity、範囲外は拒否する。
  - 出力は入力の合法手ごとにちょうど 1 件。入力順と出力順を一致させる。空候補は空結果。
  - 安全手の選択は unsafe_threshold（既定 0.5）と min_confidence（既定 0.0）。全候補が unsafe でも least-bad を返す。空候補のみ nullopt。
  - 同点は入力順で先の手。
  - 既存部品: RiskSearchStrategy、MoveSelector、MistakeCollector、BlameAssignment（いずれも実装済み）。
- テスト観点:
  - 安全手から最小 badness を選ぶ。全候補 unsafe で least-bad。同点は先頭。confidence 未満の除外。NaN と範囲外の拒否。evaluator 出力の欠落・重複・未知 Move の検出。
- 設計書: 未作成（doc/ai/katai_yatsu/BAD_MOVE_EVALUATOR_V1.md）。関連: [MISTAKE_COLLECTOR_V1.md](../training/MISTAKE_COLLECTOR_V1.md)、[BLAME_ASSIGNMENT_V1.md](../training/BLAME_ASSIGNMENT_V1.md)、[RISK_SEARCH_STRATEGY_V1.md](../training/RISK_SEARCH_STRATEGY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「BadMove」「かたいやつ」の rg -l -i: 該当なし。
  - (3) シンボル rg: BadMoveEvaluator、BadMoveScore、RuleBasedBadMoveEvaluator は無し。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/15

### #14 公式モデル: Training Recipe / source weight manifest を定義する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「公式モデルが使用したDataset Recipeとsource weightを再現可能なmanifestとして保存する」）
- 目的: 「Kadoka公式モデルとAI作成ツールの自由設定を分離するため、公式モデルが使用したDataset Recipeとsource weightを再現可能なmanifestとして保存する。」
- 完了条件:
  - [x] recipe schema（実装場所: tools/training_recipe/include/kadoka/training/training_recipe.hpp:OfficialTrainingRecipe / テスト: tests/training_recipe_test.cpp）
  - [x] validation（実装場所: tools/training_recipe/include/kadoka/training/training_recipe.hpp:validate_training_recipe / テスト: tests/training_recipe_test.cpp）
  - [x] serialization（実装場所: tools/training_recipe/include/kadoka/training/training_recipe.hpp:serialize_training_recipe、deserialize_training_recipe / テスト: tests/training_recipe_test.cpp）
  - [x] tests（テスト: tests/training_recipe_test.cpp）
  - [x] doc/training（実装場所: doc/training/TRAINING_RECIPE_V1.md / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「official model training recipe schema、dataset ids / weights、self/external/league/human source weights、architecture / config hash、champion generation、autotune config reference、evaluation result reference、duplicate dataset id検出」。
  - 重複する dataset id は検出して拒否する（training_recipe.cpp）。
  - 非対象は「Auto Tuning実行、Champion/Candidate対戦、AI作成GUI」。
- テスト観点:
  - 重みの検証。round-trip。未知の dataset 参照。再現用 hash。
- 設計書: [TRAINING_RECIPE_V1.md](../training/TRAINING_RECIPE_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「recipe」の rg -l -i: tools/training_recipe/src/training_recipe.cpp、tests/training_recipe_test.cpp。
  - (3) シンボル rg: OfficialTrainingRecipe、DatasetRegistryReference、validate_training_recipe。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/14

### #11 AI作成ツール: Parser共通I/Fと中間Record形式を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「JSON/TXT/CSV/棋譜等を共通中間表現へ変換できるParser境界を実装する」）
- 目的: 「AI作成ツールがJSON/TXT/CSV/棋譜等を共通中間表現へ変換できるParser境界を実装する。」
- 完了条件:
  - [x] Parser I/F（実装場所: tools/training_parser/include/kadoka/training/parser.hpp:Parser / テスト: tests/training_parser_test.cpp）
  - [x] 共通中間表現（実装場所: tools/training_parser/include/kadoka/training/parser.hpp:ParsedRecord / テスト: tests/training_parser_test.cpp）
  - [x] Core JSONL parser（実装場所: tools/training_parser/include/kadoka/training/core_history_parser.hpp:CoreHistoryParser / テスト: tests/training_parser_test.cpp）
  - [x] 追加reference parser（実装場所: tools/training_parser/include/kadoka/training/sfen_lines_parser.hpp:SfenLinesParser / テスト: tests/training_parser_test.cpp）
  - [x] tests（テスト: tests/training_parser_test.cpp）
  - [x] doc（実装場所: doc/training/TRAINING_PARSER_V1.md / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「Parser interface、ParsedRecord / parse error、parser registry、Kadoka Core history parser（BoardState JSONL、GameAux JSONL、game_id + ply join）、最低1種類の追加reference parser、source provenance保持」。
  - 非対象は「フォルダ再帰探索、前処理、train/validation分割、trainer、GUI、selector」。
  - 本文の重要な原則: Core 出力形式を基本の import 形式として必ずサポートし、Core schema を AI Tools 都合で変えない。
- テスト観点:
  - Core JSONL の import。BoardState と GameAux の join。不正入力。provenance。stream 入力。追加 parser。
- 設計書: [TRAINING_PARSER_V1.md](../training/TRAINING_PARSER_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「parser」の rg -l -i: tools/training_parser/src/\*.cpp、tests/training_parser_test.cpp。
  - (3) シンボル rg: Parser、ParsedRecord、ParserRegistry、CoreHistoryParser、SfenLinesParser。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/11

### #10 Model Registry: model manifest v1 とローカル登録APIを実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「bundled / downloaded / user-trained modelを同一形式で識別・登録するModel Registryの最小実装を作る」）
- 目的: 「bundled / downloaded / user-trained modelを同一形式で識別・登録するModel Registryの最小実装を作る。」
- 完了条件:
  - [x] manifest v1（実装場所: tools/model_registry/include/kadoka/model_registry/model_registry.hpp:ModelManifest / テスト: tests/kadoka_model_registry_test.cpp）
  - [x] local registry API（実装場所: tools/model_registry/include/kadoka/model_registry/model_registry.hpp:LocalModelRegistry（add、remove、list、get） / テスト: tests/kadoka_model_registry_test.cpp）
  - [x] compatibility check（実装場所: tools/model_registry/include/kadoka/model_registry/model_registry.hpp:check_compatibility / テスト: tests/kadoka_model_registry_test.cpp）
  - [x] tests（テスト: tests/kadoka_model_registry_test.cpp）
  - [x] doc/model_hub（実装場所: doc/model_hub/MODEL_REGISTRY_V1.md / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「model manifest v1、model id/version/type、format/API compatibility、source/license、required runtime/resource metadata、local registry add/remove/list/get、hash field」。
  - source_kind は bundled、downloaded、user_trained（文書の定義に従う）。
  - 非対象は「ダウンロード処理、Model Hub UI、Security sandbox、学習テンプレート」。
- テスト観点:
  - manifest の round-trip。重複 version。非互換 format。registry の再読込。
- 設計書: [MODEL_REGISTRY_V1.md](../model_hub/MODEL_REGISTRY_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「registry」「manifest」の rg -l -i: tools/model_registry/src/model_registry.cpp、tests/kadoka_model_registry_test.cpp。
  - (3) シンボル rg: ModelManifest、LocalModelRegistry、check_compatibility。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/10

### #9 Training Checkpoint: 学習状態の save/load/resume を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「長時間学習を停止し、optimizer等を含む同一状態から再開できるcheckpoint coreを実装する」）
- 目的: 「長時間学習を停止し、optimizer等を含む同一状態から再開できるcheckpoint coreを実装する。」
- 完了条件:
  - [x] save/load（実装場所: tools/checkpoint_store/include/kadoka/training/checkpoint_store.hpp:save_checkpoint、load_checkpoint / テスト: tests/checkpoint_store_test.cpp）
  - [x] resume continuity tests（テスト: tests/reference_trainer_test.cpp の test_checkpoint_resume_matches_uninterrupted）
  - [x] corruption detection（実装場所: tools/checkpoint_store/include/kadoka/training/checkpoint_store.hpp:load_checkpoint（checksum と形式 version の検証） / テスト: tests/checkpoint_store_test.cpp）
  - [x] doc（実装場所: doc/training/TRAINING_CHECKPOINT_V1.md / テスト: なし）
- 仕様（要約）:
  - 保存対象は weights、optimizer、scheduler、epoch/step、RNG、dataset cursor、training config、dataset version、metrics。
  - 実装範囲は「checkpoint manifest、atomic save、load / compatibility validation、latest pointer、resume state復元」。
  - 非対象は「GUI pause button、best model選定、定期scheduler」。
- テスト観点:
  - save と load の一致。RNG と optimizer が継続すること。破損と非互換の拒否。
- 設計書: [TRAINING_CHECKPOINT_V1.md](../training/TRAINING_CHECKPOINT_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「checkpoint」「resume」の rg -l -i: tools/checkpoint_store、tests/checkpoint_store_test.cpp、tests/reference_trainer_test.cpp。
  - (3) シンボル rg: CheckpointState、save_checkpoint、load_checkpoint、rng_state。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/9

### #8 Multi-engine Relabeling: 1局面を複数AIへ再評価して結果を追記する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「1つの既存局面を複数AIへ評価依頼し、元データを上書きせず再評価結果として追記する」）
- 目的: 「1つの既存局面を複数AIへ評価依頼し、元データを上書きせず再評価結果として追記する最小Relabel処理を実装する。」
- 完了条件:
  - [x] relabel API（実装場所: tools/relabeler/include/kadoka/relabel/relabeler.hpp:RelabelEvaluator、RelabelRecord / テスト: tests/kadoka_relabeler_test.cpp）
  - [x] 2つ以上のAIで再評価可能（実装場所: tools/relabeler/include/kadoka/relabel/relabeler.hpp:RelabelSource（評価者の一覧） / テスト: tests/kadoka_relabeler_test.cpp）
  - [x] provenance保存（実装場所: tools/relabeler/include/kadoka/relabel/relabeler.hpp:RelabelEvaluation / テスト: tests/kadoka_relabeler_test.cpp）
  - [x] tests（テスト: tests/kadoka_relabeler_test.cpp）
- 仕様（要約）:
  - 実装範囲は「input position/sample id、evaluator participant list、candidate move / score / policy/value/Q等、evaluator version / config / rating記録、before/after provenance、disagreementを保持、GameRecord/Dataset recordへappend」。
  - 評価の状態は completed と failed。失敗した評価者がいても他の結果を保持する。
  - 非対象は「priority sampling、計算資源スケジューリング、confidence再計算ループ」。
- テスト観点:
  - 複数 AI の結果が併存すること。失敗 AI があっても他の結果が残ること。元のラベルが壊れないこと。
- 設計書: [MULTI_ENGINE_RELABELING_V1.md](../ai/MULTI_ENGINE_RELABELING_V1.md)
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「relabel」の rg -l -i: tools/relabeler/src、tests/kadoka_relabeler_test.cpp。
  - (3) シンボル rg: RelabelEvaluator、RelabelEvaluation、RelabelRecord。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/8

### #6 共通学習データ: BoardState/GameAux参照型 TrainingRecord schema v1を実装する

- 確認日: 2026-12-17
- 分類: 基盤・ツール（根拠: 「self-play / league / external gameを学習・評価へ接続する共通TrainingRecord schema v1を実装する」）
- 目的: 「Game Coreが出力するBoardState JSONL / GameAux JSONLを原本として、self-play / league / external gameを学習・評価へ接続する共通TrainingRecord schema v1を実装する。」
- 完了条件:
  - [ ] schema v1（未実装。TrainingRecord は見つからず。tools/training_sample の TrainingSample は別形式 / テスト: なし）
  - [ ] encode/decode API（TrainingRecord 向けは未実装 / テスト: なし）
  - [ ] #85 join（未実装。training_sample に game_id と ply の参照は無し / テスト: なし）
  - [ ] tests（未実装 / テスト: なし）
  - [ ] doc/specifications（未実装: TrainingRecord の文書は未作成。関連: [GAME_HISTORY_RECORD.md](../specifications/GAME_HISTORY_RECORD.md) / テスト: なし）
- 仕様（要約）:
  - 実装範囲は「game_id + ply によるBoardState/GameAux参照、source participant / opponent participant、source_layer / opponent_layer、observed move と training target の分離、model/checkpoint/config hash、schema_version、encode/decode、streamingを妨げないrecord境界、BoardStateを必要時にjoinするreader hook」。
  - 盤面の正本は #85 の BoardState JSONL、補助対局情報の正本は #85 の GameAux JSONL。Coreの対局原本 schema を重複定義しない。
  - 非対象は「confidence計算、relabel処理、Dataset Pool、Core履歴出力」。
- テスト観点:
  - game_id と ply の join。BoardState と GameAux の参照。observed move と training target の分離。round-trip。未知の optional field。schema version の不一致。
- 設計書: 未作成（関連: [TRAINING_SAMPLE_V1.md](../training/TRAINING_SAMPLE_V1.md)、[GAME_HISTORY_RECORD.md](../specifications/GAME_HISTORY_RECORD.md)）
- 実装場所の探し方:
  - (1) 番号参照（tools tests engine）: 該当なし。
  - (2) 「TrainingRecord」「training_sample」の rg -l -i: tools/training_sample（TrainingSample、別形式）、tools/training_parser（CoreHistoryParser の BoardState 読込）。
  - (3) シンボル rg: TrainingRecord は無し。TrainingSample（schema_version = 1）と CoreHistoryParser は別物。
- GitHub: https://github.com/tomiya7688/Kadoka-shougi-ai/issues/6
