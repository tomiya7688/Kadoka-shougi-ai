# 欠落リスト: yunomi-bat

- 目的: 対象 AI の設計にあって未実装の項目を、完了条件ごとに一覧にします。

- 最終確認日: 2026-12-18

- AI 本体: 実装中（#57 の評価器、#58 の sample 形式と Dataset Pool 保存を実装。ブランチ `claude/ai-yunomi-bat-continue`）

- 読み方: 「達成」は実装と試験の両方を確認したもの。「部分」は一部だけ。「未達」は実装または試験が無いもの。

- 状態: 未承認（承認欄は空。主担当が確認して日付を書く）

- 対象: Issue #57（Path-aware candidate evaluator 最小実装）、Issue #58（経路付き学習Sample形式とexporter）

- 基準: 本ブランチの HEAD。試験は `ctest -R "path_evaluator_test|training_sample_pool_test|training_sample_test|path_history_test"` で実行（全件合格）。

## 1. 完了条件の表

| 項目                          | Issue | 設計書                                         | 実装                                                                                                        | 試験                                                                | 状態  |
| --------------------------- | ----- | ------------------------------------------- | --------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------- | --- |
| evaluator（候補手評価の I/F）       | #57   | `doc/ai/mine_learning/PATH_EVALUATOR_V1.md` | `ai_package/include/kadoka/ai_package/path_evaluator.hpp`（`CandidateEvaluator`、`TableCandidateEvaluator`） | `tests/path_evaluator_test.cpp`                                   | 達成  |
| path input（現局面＋PathHistory） | #57   | `PATH_EVALUATOR_V1.md`（I/F・規則1）             | `EvaluationRequest`（`history`）と `validate_request`                                                        | `test_path_input_reaches_hook`、`test_invalid_inputs_are_rejected` | 達成  |
| fallback（空モデル時の退避）          | #57   | `PATH_EVALUATOR_V1.md`（規則2）                 | `ai_package/src/path_evaluator.cpp` の `fallback_result`                                                   | `test_fallback_on_empty_model`、`test_fallback_ignores_hook`       | 達成  |
| tests（#57 用）                | #57   | `PATH_EVALUATOR_V1.md`（試験）                  | `CMakeLists.txt` に `path_evaluator_test`                                                                  | ctest 合格                                                          | 達成  |
| sample schema               | #58   | `doc/training/TRAINING_SAMPLE_V1.md`        | `tools/training_sample/include/kadoka/training_sample/training_sample.hpp`                                | `tests/training_sample_test.cpp`                                  | 達成  |
| exporter                    | #58   | `TRAINING_SAMPLE_V1.md`                     | `export_json_lines`、`tools/training_sample/src/training_sample.cpp`                                       | `training_sample_test`（`test_exporter`）                           | 達成  |
| round-trip tests            | #58   | `TRAINING_SAMPLE_V1.md`                     | `parse_json_line` と `to_json_line`                                                                        | `test_round_trip`、`test_path_history_identity`                    | 達成  |

## 2. 本文の実装範囲にある項目

| 項目                   | Issue   | 状態       | 根拠                                                                                                                                            |
| -------------------- | ------- | -------- | --------------------------------------------------------------------------------------------------------------------------------------------- |
| history feature hook | #57     | 達成       | `HistoryFeatureHook`、`make_recent_move_hook`（`test_recent_move_hook`）                                                                         |
| candidate ranking    | #57     | 達成       | `TableCandidateEvaluator::evaluate`（`test_table_ranking`、`test_stable_ties`）                                                                  |
| Dataset Pool への保存    | #58     | 達成       | `tools/training_sample/include/kadoka/training_sample/dataset_pool.hpp`（`test_dataset_pool_round_trip`）                                       |
| 評価表の生成と復元            | #57・#58 | 達成       | `tools/training_sample/include/kadoka/training_sample/move_score_table.hpp`（`test_build_move_score_table`、`test_move_score_table_round_trip`） |
| 採用判定の関数              | #57     | 達成（関数のみ） | `is_adopted`（`test_adoption_requires_path_gain`）                                                                                              |

## 3. 未達の項目（Issue 番号つき）

- #57: 採用条件（同一条件の未学習評価で経路寄与・棋力を実測し、閾値を定める）。閾値は「実測後に定義」で未定。実測の実験コマンドは `PATH_EVALUATOR_V1.md` の未決事項。未達。
- #57・#58: 採用条件の「既存本文の優先順位・制約」「経路再現性・下流効果」の指標。指標の定義が未確定。未達。
- #57: 仮の閾値（`min_path_gain`・`max_strength_loss`・`RecentMoveHookSettings` の既定値）は #57 の仮値で、採用の根拠にしない。

## 4. 承認

- 承認日: （未承認）
